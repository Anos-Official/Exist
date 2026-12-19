#pragma once
// Controller-owned, bounded policy. Timing changes implementation choices,
// never the rule order, logical budget, chosen branch or publication order.
enum class Strategy:uint8_t {Interpret,Bytecode,Native,Direct,Fusion,Serial,BC2,BC4,BC8,N2,N4,N8,Count};
enum class Family:uint8_t {Scalar,Projection,Normalize,Strand,Depth,Batch,Count};
inline const char* strategy_name(Strategy m){
    static constexpr const char* names[]={"interpret","bytecode","native","direct","fusion","serial","bytecode2","bytecode4","bytecode8","native2","native4","native8"};
    return names[static_cast<size_t>(m)];
}
inline const char* family_name(Family f){
    static constexpr const char* names[]={"scalar","projection","normalize","strand","depth","batch"};
    return names[static_cast<size_t>(f)];
}
inline uint32_t strategy_bit(Strategy m){return 1u<<static_cast<unsigned>(m);}
inline size_t strategy_lanes(Strategy m){
    switch(m){case Strategy::BC2:case Strategy::N2:return 2;case Strategy::BC4:case Strategy::N4:return 4;
    case Strategy::BC8:case Strategy::N8:return 8;default:return 1;}
}
inline bool strategy_native(Strategy m){return m==Strategy::Native||m==Strategy::N2||m==Strategy::N4||m==Strategy::N8;}
inline Strategy lane_strategy(bool native,size_t lanes){
    return lanes>=8?(native?Strategy::N8:Strategy::BC8):lanes>=4?(native?Strategy::N4:Strategy::BC4):
        lanes>=2?(native?Strategy::N2:Strategy::BC2):(native?Strategy::Native:Strategy::Bytecode);
}
inline uint32_t parallel_options(bool native,size_t limit){
    uint32_t options=0;
    for(size_t n:{2u,4u,8u})if(n<=limit)options|=strategy_bit(lane_strategy(native,n));
    return options;
}
inline size_t size_class(size_t n){size_t k=0;while(n>1){n>>=1;++k;}return k;}
inline uint64_t policy_hash(uint64_t a,uint64_t b){
    return a^(b+0x9e3779b97f4a7c15ull+(a<<6)+(a>>2));
}
struct AdaptivePolicy {
    static constexpr size_t MODES=static_cast<size_t>(Strategy::Count),FAMILIES=static_cast<size_t>(Family::Count),SLOTS=128;
    struct Measure {double ns=0;uint32_t samples=0;};
    struct Profile {uint64_t key=0;bool valid=false;uint32_t calls=0;size_t work=0;std::array<Measure,MODES> cost{};};
    using Clock=std::chrono::steady_clock;
    struct Decision {Family family;uint64_t key;Strategy mode;Clock::time_point start;bool timed;};
    std::array<std::array<Profile,SLOTS>,FAMILIES> profiles{};
    std::array<std::array<uint64_t,MODES>,FAMILIES> counts{};
    std::array<Strategy,FAMILIES> last{};
    uint64_t observations=0,explorations=0,invalidations=0;
    static size_t slot(uint64_t key){return static_cast<size_t>((key^(key>>32)^(key>>13))%SLOTS);}
    Profile& profile(Family f,uint64_t key){
        auto& p=profiles[static_cast<size_t>(f)][slot(key)];
        if(!p.valid||p.key!=key){p=Profile{};p.key=key;p.valid=true;}
        return p;
    }
    void record(Family f,Strategy mode){
        auto i=static_cast<size_t>(f);++counts[i][static_cast<size_t>(mode)];last[i]=mode;
    }
    void invalidate(){for(auto& family:profiles)for(auto& p:family)p.valid=false;++invalidations;}
    void reset(){invalidate();counts={};last={};observations=explorations=invalidations=0;}
    // Coarse policies start from a cost-model recommendation. Explore on
    // actual invocations only; periodically refresh measurements as costs move.
    Decision choose(Family f,uint64_t key,uint32_t allowed,Strategy preferred){
        auto& p=profile(f,key);if(p.calls<UINT32_MAX)++p.calls;
        if((allowed&(allowed-1))==0){record(f,preferred);return {f,key,preferred,Clock::time_point{},false};}
        Strategy selected=preferred;
        bool explored=false;
        if(p.calls>1){
            double best=std::numeric_limits<double>::infinity();
            for(size_t i=0;i<MODES;++i)if((allowed&(1u<<i))&&p.cost[i].samples&&p.cost[i].ns<best){
                best=p.cost[i].ns;selected=static_cast<Strategy>(i);
            }
            // Probe unsampled modes on alternate invocations, then refresh
            // the least-sampled option periodically, including cold JIT costs.
            if(p.calls%2==0){
                for(size_t i=0;i<MODES;++i)if((allowed&(1u<<i))&&!p.cost[i].samples){selected=static_cast<Strategy>(i);explored=true;break;}
            }
            if(!explored&&p.calls%16==0){
                uint32_t least=UINT32_MAX;
                for(size_t i=0;i<MODES;++i)if((allowed&(1u<<i))&&p.cost[i].samples<least){least=p.cost[i].samples;selected=static_cast<Strategy>(i);}
                explored=true;
            }
        }
        if(!(allowed&strategy_bit(selected)))selected=preferred;
        if(explored)++explorations;
        record(f,selected);
        // Single-option workloads need no timing or learning overhead.
        bool timed=(allowed&(allowed-1))!=0;
        return {f,key,selected,timed?Clock::now():Clock::time_point{},timed};
    }
    void observe(const Decision& d,size_t work){
        if(!d.timed)return;
        auto& p=profiles[static_cast<size_t>(d.family)][slot(d.key)];
        if(!p.valid||p.key!=d.key)return;
        const double ns=std::chrono::duration<double,std::nano>(Clock::now()-d.start).count()/double(std::max<size_t>(1,work));
        auto& m=p.cost[static_cast<size_t>(d.mode)];
        // Rapid response to warmup on the second sample; EWMA thereafter.
        m.ns=m.samples==0?ns:m.samples==1?m.ns*.25+ns*.75:m.ns*.75+ns*.25;
        if(m.samples<UINT32_MAX)++m.samples;
        ++observations;
    }
    std::string summary()const{
        std::string out="adaptive observations="+std::to_string(observations)+" explorations="+std::to_string(explorations)+" invalidations="+std::to_string(invalidations);
        for(size_t f=0;f<FAMILIES;++f){
            bool any=false;for(auto count:counts[f])any|=count!=0;if(!any)continue;
            out+="\n  "+std::string(family_name(static_cast<Family>(f)))+" last="+strategy_name(last[f]);
            for(size_t i=0;i<MODES;++i)if(counts[f][i])out+=" "+std::string(strategy_name(static_cast<Strategy>(i)))+"="+std::to_string(counts[f][i]);
        }
        return out;
    }
};
