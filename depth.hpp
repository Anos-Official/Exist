#pragma once
// Depth follows ordered branches until a structural requirement is satisfied.
// Traversal is bounded independently by visited occurrences and branch length.
enum class DepthState {Found,Exhausted,Budget,DepthLimit};
inline const char* depth_name(DepthState state){
    switch(state){case DepthState::Found:return "found";case DepthState::Exhausted:return "exhausted";
    case DepthState::Budget:return "budget";case DepthState::DepthLimit:return "depth-limit";}
    return "unknown";
}
struct DepthResult {
    DepthState state=DepthState::Exhausted;
    size_t visits=0;
    Id value=NONE;
    std::vector<size_t> path;
    std::vector<Id> ancestors;
    Engine::Bindings bindings{};
};
#include "depth_parallel.hpp"
struct Depth {
    Engine& e;
    LanePool* lanes=nullptr;
    size_t parallel_branches=0,speculative_visits=0;
    explicit Depth(Engine& engine,LanePool* pool=nullptr):e(engine),lanes(pool){}

    static unsigned variables(const Expr& pattern){
        if(pattern.var>=0){if(pattern.var>=16)throw std::runtime_error("invalid depth variable");return 1u<<pattern.var;}
        unsigned mask=0;for(const auto& child:pattern.args)mask|=variables(child);return mask;
    }
    DepthResult serial_search(Id root,const Expr& goal,bool expand=false,size_t budget=1000,size_t levels=512){
        if(!e.a.valid(root)||budget>1000000||levels>512)throw std::runtime_error("invalid depth root or limits");
        variables(goal);
        DepthResult result;bool truncated=false;
        Sym expand_tag=expand?e.a.symbol("Expand"):0,branch_tag=expand?e.a.symbol("Branch"):0;
        auto descend=[&](auto&& self,Id node)->bool{
            if(result.visits==budget){result.state=DepthState::Budget;return true;}
            ++result.visits;Engine::Bindings bindings;bindings.fill(NONE);
            if(e.match(goal,node,bindings)){result.state=DepthState::Found;result.value=node;result.bindings=bindings;return true;}
            Node branch=e.a.nodes.at(node);
            if(expand){
                auto next=e.rewrite(e.a.make_known(expand_tag,&node,1));
                if(!next)return false;
                branch=e.a.nodes.at(*next);
                if(branch.tag!=branch_tag)throw std::runtime_error("Expand must produce Branch");
            }
            if(result.path.size()==levels){truncated|=branch.arity!=0;return false;}
            result.ancestors.push_back(node);
            for(size_t i=0;i<branch.arity;++i){
                result.path.push_back(i);
                if(self(self,branch.args[i]))return true;
                result.path.pop_back();
            }
            result.ancestors.pop_back();return false;
        };
        if(!descend(descend,root))result.state=truncated?DepthState::DepthLimit:DepthState::Exhausted;
        if(result.state!=DepthState::Found){result.path.clear();result.ancestors.clear();}
        return result;
    }
    DepthResult search_impl(Id root,const Expr& goal,bool expand,size_t budget,size_t levels,size_t active){
        parallel_branches=speculative_visits=0;
        if(!e.a.valid(root)||budget>1000000||levels>512)throw std::runtime_error("invalid depth root or limits");
        variables(goal);
        // Small budgets and explicit serial mode avoid synchronization.
        if(!lanes||active<2||lanes->size()<2||budget<32||!levels||e.backend==Backend::Interpreted){
            if(expand||e.backend==Backend::Interpreted)return serial_search(root,goal,expand,budget,levels);
            DepthLane lane(e);lane.run(root,goal,false,0,0,budget,levels);
            if(lane.error)std::rethrow_exception(lane.error);
            return std::move(lane.result);
        }
        Sym expand_tag=expand?e.a.symbol("Expand"):0,branch_tag=expand?e.a.symbol("Branch"):0;
        DepthResult prefix;
        Id current=root;size_t level=0;
        // Descend through a unary prefix until actual parallel work exists.
        for(;;){
            if(prefix.visits==budget){prefix.state=DepthState::Budget;break;}
            ++prefix.visits;Engine::Bindings binding;binding.fill(NONE);
            if(e.match(goal,current,binding)){prefix.state=DepthState::Found;prefix.value=current;prefix.bindings=binding;return prefix;}
            Node branch=e.a.nodes.at(current);
            if(expand){
                auto next=e.rewrite(e.a.make_known(expand_tag,&current,1));
                if(!next)break;
                branch=e.a.nodes.at(*next);
                if(branch.tag!=branch_tag)throw std::runtime_error("Expand must produce Branch");
            }
            if(!branch.arity)break;
            if(level==levels){prefix.state=DepthState::DepthLimit;break;}
            if(branch.arity==1){prefix.path.push_back(0);prefix.ancestors.push_back(current);current=branch.args[0];++level;continue;}
            size_t remaining=budget-prefix.visits;
            if(!remaining){prefix.state=DepthState::Budget;break;}
            std::vector<DepthLane> branches;branches.reserve(branch.arity);
            for(size_t i=0;i<branch.arity;++i)branches.emplace_back(e);
            std::atomic<size_t> winner{branch.arity};
            parallel_branches=branch.arity;
            lanes->run(branch.arity,[&](size_t i){
                auto& lane=branches[i];
                lane.run(branch.args[i],goal,expand,expand_tag,branch_tag,remaining,levels-level-1,&winner,i);
                if(lane.result.state==DepthState::Found||lane.error){
                    size_t old=winner.load(std::memory_order_relaxed);
                    while(i<old&&!winner.compare_exchange_weak(old,i,std::memory_order_relaxed)){}
                }
            },active);
            for(auto& lane:branches)speculative_visits+=lane.result.visits;
            bool truncated=false;
            for(size_t i=0;i<branch.arity;++i){
                auto& lane=branches[i];auto& r=lane.result;
                if(!remaining){prefix.state=DepthState::Budget;break;}
                // The branch may have exceeded its *logical* remaining
                // budget. Replay only that boundary branch, never later ones.
                if(r.visits>remaining){
                    lane.run(branch.args[i],goal,expand,expand_tag,branch_tag,remaining,levels-level-1);
                    speculative_visits+=r.visits;
                }
                if(lane.interrupted)throw std::runtime_error("depth ordering invariant");
                if(lane.error)std::rethrow_exception(lane.error);
                prefix.visits+=r.visits;remaining-=r.visits;
                if(r.state==DepthState::Found){
                    if(expand)lane.overlay.import(r,e.a);
                    prefix.state=r.state;prefix.value=r.value;prefix.bindings=r.bindings;
                    prefix.path.push_back(i);prefix.ancestors.push_back(current);
                    prefix.path.insert(prefix.path.end(),r.path.begin(),r.path.end());
                    prefix.ancestors.insert(prefix.ancestors.end(),r.ancestors.begin(),r.ancestors.end());
                    return prefix;
                }
                if(r.state==DepthState::Budget){prefix.state=r.state;break;}
                truncated|=r.state==DepthState::DepthLimit;
                prefix.state=truncated?DepthState::DepthLimit:DepthState::Exhausted;
            }
            break;
        }
        prefix.path.clear();prefix.ancestors.clear();return prefix;
    }
    DepthResult search(Id root,const Expr& goal,bool expand=false,size_t budget=1000,size_t levels=512){
        size_t limit=lanes?lanes->size():1;
        if(!e.automatic())return search_impl(root,goal,expand,budget,levels,limit);
        if(!e.a.valid(root)||budget>1000000||levels>512)throw std::runtime_error("invalid depth root or limits");
        variables(goal);
        // Bounded structural lookahead; no rule execution and no allocations.
        size_t estimated=0;bool early=false;
        if(!expand&&goal.var<0&&budget>=32&&levels){
            auto probe=[&](auto&& self,Id id,size_t level)->void{
                if(estimated>=64||early)return;
                ++estimated;const auto& n=e.a.nodes[id];
                if(n.tag==goal.tag&&n.arity==goal.args.size()){early=true;return;}
                if(level==levels)return;
                for(size_t i=0;i<n.arity;++i)self(self,n.args[i],level+1);
            };probe(probe,root,0);
        }
        bool can=limit>1&&budget>=128&&levels>0&&goal.var<0&&
            (expand?levels>=4:estimated==64&&!early);
        const auto& n=e.a.nodes[root];
        uint64_t key=policy_hash(Engine::key(n.tag,n.arity),goal.var<0?Engine::key(goal.tag,goal.args.size()):UINT32_MAX);
        key=policy_hash(key,(size_class(budget)<<12)|(size_class(levels)<<7)|(limit<<1)|size_t(expand));
        uint32_t options=strategy_bit(Strategy::Serial);
        if(can)options|=parallel_options(false,std::min<size_t>(limit,4));
        Strategy preferred=can?(expand&&budget<512?Strategy::Serial:lane_strategy(false,std::min<size_t>(limit,4))):Strategy::Serial;
        auto decision=e.policy().choose(Family::Depth,key,options,preferred);
        auto result=search_impl(root,goal,expand,budget,levels,strategy_lanes(decision.mode));
        e.policy().observe(decision,result.visits);return result;
    }
    DepthResult edit(Slots& slots,const std::string& name,const Expr& goal,const Expr& replacement,size_t budget=1000,size_t levels=512){
        if(&slots.e!=&e)throw std::runtime_error("depth engine mismatch");
        if(variables(replacement)&~variables(goal))throw std::runtime_error("unbound depth replacement variable");
        auto result=search(slots.get(name),goal,false,budget,levels);
        if(result.state!=DepthState::Found)return result;
        Id next=e.build(replacement,result.bindings);
        for(size_t i=result.path.size();i>0;--i){
            Node parent=e.a.nodes.at(result.ancestors[i-1]);
            parent.args[result.path[i-1]]=next;
            next=e.a.make_known(parent.tag,parent.args.data(),parent.arity);
        }
        slots.set(name,next);
        return result;
    }
    std::string describe(const DepthResult& result)const{
        std::string out=std::string("depth ")+depth_name(result.state)+" visits="+std::to_string(result.visits);
        if(result.state==DepthState::Found){
            out+=" path=/";for(size_t i=0;i<result.path.size();++i){if(i)out+="/";out+=std::to_string(result.path[i]);}
            out+=" "+e.a.show(result.value);
        }
        if(parallel_branches)out+=" branches="+std::to_string(parallel_branches)+" lane_visits="+std::to_string(speculative_visits);
        return out;
    }
};
