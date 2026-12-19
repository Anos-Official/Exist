#pragma once
// A worker builds a private proposal. Only the controller can allocate in Arena.
struct StrandProposal {
    static constexpr Id LOCAL=0x80000000u;
    std::vector<Node> staged;
    std::array<Id,4> output{};
    bool matched=false;
    std::exception_ptr error;
    std::optional<std::array<Id,4>> publish(Arena& a){
        if(error)std::rethrow_exception(error);
        if(!matched)return {};
        std::array<Id,MAX_REGS> ids;size_t count=0;
        auto resolve=[&](Id id){return id&LOCAL?ids[id&~LOCAL]:id;};
        for(auto& n:staged){
            std::array<Id,4> args{};
            for(size_t j=0;j<n.arity;++j)args[j]=resolve(n.args[j]);
            ids[count++]=a.make_hot(n.tag,args.data(),n.arity);
        }
        for(auto& id:output)id=resolve(id);
        return output;
    }
};
struct StrandJob {
    std::array<Id,4> input{};
    size_t count=0;uint64_t native_calls=0;
    StrandProposal proposal;
};
class StrandPool {
    const Engine& engine;
    const Sym resume,commit;
    static constexpr size_t CHUNK=16,MAX_CHUNKS=32;
    struct Chunk {std::vector<const CompiledRule*> rules;std::unique_ptr<NativeProgram> program;};
    std::array<std::vector<Chunk>,5> groups;
    size_t revision=SIZE_MAX;
    bool attempted=false;
public:
    LanePool lanes;
    uint64_t native_calls=0,compile_batches=0,compiled_chunks=0,code_bytes=0,compile_jobs=0;
    StrandPool(const Engine& e,Sym r,Sym c,size_t count):engine(e),resume(r),commit(c),lanes(count){}
    // Generate independent, priority-preserving contiguous rule chunks.
    // Installation happens only after all executable pages are sealed.
    void prepare(){
        if(revision==engine.code.size()&&attempted)return;
        revision=engine.code.size();attempted=true;
        for(auto& v:groups)v.clear();
        code_bytes=0;
        if((engine.backend!=Backend::Native&&!engine.automatic())||!engine.native_enabled||!engine.wildcards.empty())return;
        std::vector<Chunk*> pending;
        for(size_t count=1;count<=4;++count){
            const auto* bucket=engine.lookup(resume,count);
            if(!bucket||bucket->empty()||bucket->size()>CHUNK*MAX_CHUNKS)continue;
            bool safe=true;for(auto i:*bucket)if(!engine.code[i].projectable(commit,count)){safe=false;break;}
            if(!safe)continue;
            auto& g=groups[count];g.reserve((bucket->size()+CHUNK-1)/CHUNK);
            for(size_t offset=0;offset<bucket->size();offset+=CHUNK){
                g.emplace_back();auto& chunk=g.back();
                for(size_t i=offset;i<std::min(offset+CHUNK,bucket->size());++i)chunk.rules.push_back(&engine.code[(*bucket)[i]]);
            }
            for(auto& chunk:g)pending.push_back(&chunk);
        }
        if(pending.empty())return;
        ++compile_batches;compile_jobs+=pending.size();
        std::vector<std::vector<uint8_t>> emitted(pending.size());
        lanes.run(pending.size(),[&](size_t i){
            try{emitted[i]=NativeProgram::emit_many(pending[i]->rules,true,true);}
            catch(...){/* failed compilation retains portable group execution */}
        });
        try{
            auto batch=NativeProgram::install_batch(emitted);
            for(size_t i=0;i<pending.size();++i)pending[i]->program=std::move(batch[i]);
        }catch(...){/* allocation failure retains portable group execution */}
        for(auto& g:groups)for(auto& chunk:g)if(chunk.program){++compiled_chunks;code_bytes+=chunk.program->size;}
    }
    void plan(StrandJob& job,bool use_native=true)const{
        const auto* bucket=engine.lookup(resume,job.count);
        if(!bucket)return;
        std::array<Id,MAX_REGS> regs;
        const Arena& arena=engine.a;
        auto& p=job.proposal;
        auto portable=[&](const CompiledRule& rule){
            const auto& first=rule.tests.front();
            for(size_t j=0;j<job.count;++j)regs[first.other+j]=job.input[j];
            if(!rule.match_from(arena,regs,1))return false;
            for(size_t j=0;j+1<rule.builds.size();++j){
                const auto& b=rule.builds[j];
                if(b.constant!=NONE){regs[b.dest]=b.constant;continue;}
                Node n{b.tag,b.arity,{}};
                for(size_t k=0;k<b.arity;++k)n.args[k]=regs[b.args[k]];
                regs[b.dest]=StrandProposal::LOCAL|static_cast<Id>(p.staged.size());
                p.staged.push_back(n);
            }
            const auto& out=rule.builds.back();
            for(size_t j=0;j<job.count;++j)p.output[j]=regs[out.args[j]];
            p.matched=true;return true;
        };
        const auto& group=groups[job.count];
        if(use_native&&!group.empty()){
            NativeContext ctx{&engine.a,arena.nodes.data(),regs.data(),{},{},{},{},&p.staged};
            for(size_t j=0;j<job.count;++j)ctx.input[j]=job.input[j];
            for(const auto& chunk:group){
                if(chunk.program){
                    ++job.native_calls;
                    Id status=chunk.program->call(&ctx);
                    if(ctx.error)std::rethrow_exception(ctx.error);
                    if(status!=NONE){std::copy_n(ctx.output,job.count,p.output.begin());p.matched=true;return;}
                }else for(auto* rule:chunk.rules)if(portable(*rule))return;
            }
        }else for(auto i:*bucket)if(portable(engine.code[i]))return;
    }
    void run(std::vector<StrandJob>& batch,bool use_native=true,size_t limit=SIZE_MAX){
        if(use_native)prepare();
        lanes.run(batch.size(),[&](size_t i){
            auto& job=batch[i];try{plan(job,use_native);}catch(...){job.proposal.error=std::current_exception();}
        },limit);
        for(auto& job:batch)native_calls+=job.native_calls;
    }
};
