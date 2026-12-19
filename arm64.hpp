#pragma once
// AArch64 AAPCS64/Windows ARM64 lowering. Each validated instruction is
// emitted as a direct helper call; no runtime bytecode loop. The helper ABI
// uses x0..x3, x19 preserves the context, and SP remains 16-byte aligned.
inline uint32_t arm_test(NativeContext* c,uint32_t src,uint32_t other,uint32_t header) noexcept{
    const Node& n=c->nodes[c->regs[src]];
    if((n.tag|(uint32_t(n.arity)<<29))!=header)return 0;
    for(size_t i=0;i<n.arity;++i)c->regs[other+i]=n.args[i];
    return 1;
}
inline uint32_t arm_eq(NativeContext* c,uint32_t x,uint32_t y) noexcept{return native_equal(c,c->regs[x],c->regs[y]);}
inline Id arm_build(NativeContext* c,uint32_t tag,uint32_t arity,uint64_t packed) noexcept{
    Id args[4]{};for(size_t i=0;i<arity;++i)args[i]=c->regs[(packed>>(16*i))&65535];
    return native_make(c,tag,arity,args);
}
class Arm64Emitter {
    std::vector<uint32_t> words;
    std::vector<size_t> fails,fatal;
    void emit(uint32_t word){words.push_back(word);}
    void imm(unsigned reg,uint64_t value,bool wide=false){
        emit((wide?0xd2800000u:0x52800000u)|((uint32_t(value)&65535)<<5)|reg);
        for(unsigned shift=1;shift<(wide?4u:2u);++shift)if((value>>(shift*16))&65535)
            emit((wide?0xf2800000u:0x72800000u)|(shift<<21)|((uint32_t(value>>(shift*16))&65535)<<5)|reg);
    }
    void load(unsigned reg,unsigned base,size_t offset){emit(0xb9400000u|(uint32_t(offset/4)<<10)|(base<<5)|reg);}
    void store(unsigned reg,unsigned base,size_t offset){emit(0xb9000000u|(uint32_t(offset/4)<<10)|(base<<5)|reg);}
    void ctx(){emit(0xaa1303e0u);}
    void call(uintptr_t address){imm(16,address,true);emit(0xd63f0200u);}
    void branch(std::vector<size_t>& list,uint32_t op){list.push_back(words.size());emit(op);}
    void patch(std::vector<size_t>& list,size_t target){for(size_t p:list){auto d=static_cast<int64_t>(target)-static_cast<int64_t>(p);if(d<-(1<<18)||d>=(1<<18))throw std::runtime_error("ARM64 branch range");words[p]|=(static_cast<uint32_t>(d)&0x7ffffu)<<5;}list.clear();}
    void ret(){emit(0xa8c17bf3u);emit(0xd65f03c0u);}
    void cmp(unsigned value){emit(0x7100001fu|(value<<10));}
    void regs(){emit(0xf9400000u|(uint32_t(offsetof(NativeContext,regs)/8)<<10)|(19u<<5)|9u);}
public:
    static std::vector<uint8_t> emit_many(const std::vector<const CompiledRule*>& rules,bool projected,bool group){
        Arm64Emitter w;w.emit(0xa9bf7bf3u);w.emit(0xaa0003f3u);
        for(auto rp:rules){
            auto& rule=*rp;
            if(group){w.regs();auto& first=rule.tests.front();for(size_t i=0;i<first.arity;++i){w.load(10,19,offsetof(NativeContext,input)+i*4);w.store(10,9,(first.other+i)*4);}}
            for(size_t i=projected?1:0;i<rule.tests.size();++i){
                auto& t=rule.tests[i];w.ctx();w.imm(1,t.src);w.imm(2,t.other);
                if(t.op==MatchOp::Equal){w.call(reinterpret_cast<uintptr_t>(&arm_eq));w.cmp(2);w.branch(w.fatal,0x54000000u);}
                else{w.imm(3,t.tag|(uint32_t(t.arity)<<29));w.call(reinterpret_cast<uintptr_t>(&arm_test));}
                w.branch(w.fails,0x34000000u);
            }
            for(size_t i=0;i<rule.builds.size()-(projected?1u:0u);++i){
                auto& b=rule.builds[i];
                if(b.constant!=NONE)w.imm(0,b.constant);
                else{
                    uint64_t packed=0;for(size_t j=0;j<b.arity;++j)packed|=uint64_t(b.args[j])<<(16*j);
                    w.ctx();w.imm(1,b.tag);w.imm(2,b.arity);w.imm(3,packed,true);
                    w.call(reinterpret_cast<uintptr_t>(&arm_build));
                    // CMN w0,#1 detects NONE (unsigned all ones).
                    w.emit(0x3100041fu);w.branch(w.fatal,0x54000000u);
                }
                w.regs();w.store(0,9,b.dest*4);
            }
            w.regs();
            if(projected){auto& b=rule.builds.back();for(size_t j=0;j<b.arity;++j){w.load(10,9,b.args[j]*4);w.store(10,19,offsetof(NativeContext,output)+j*4);}w.imm(0,0);}
            else w.load(0,9,rule.result*4);
            w.ret();w.patch(w.fails,w.words.size());
        }
        w.patch(w.fatal,w.words.size());w.imm(0,NONE);w.ret();
        std::vector<uint8_t> bytes;bytes.reserve(w.words.size()*4);
        for(auto x:w.words)for(unsigned i=0;i<4;++i)bytes.push_back(uint8_t(x>>(i*8)));
        return bytes;
    }
};
