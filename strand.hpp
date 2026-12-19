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
        std::vector<Id> ids;ids.reserve(staged.size());
        auto resolve=[&](Id id){return id&LOCAL?ids.at(id&~LOCAL):id;};
        for(auto& n:staged){
            std::array<Id,4> args{};
            for(size_t j=0;j<n.arity;++j)args[j]=resolve(n.args[j]);
            ids.push_back(a.make_known(n.tag,args.data(),n.arity));
        }
        for(auto& id:output)id=resolve(id);
        return output;
    }
};
struct StrandJob {
    std::array<Id,4> input{};
    size_t count=0;
    StrandProposal proposal;
};
class StrandPool {
    const Engine& engine;
    const Sym resume;
    std::vector<std::thread> workers;
    std::mutex mutex;
    std::condition_variable start,finished;
    bool stopping=false;
    size_t generation=0,remaining=0,width=0;
    std::vector<StrandJob>* jobs=nullptr;
    void plan(StrandJob& job)const{
        const auto* bucket=engine.lookup(resume,job.count);
        if(!bucket)return;
        std::array<Id,MAX_REGS> regs;
        const Arena& arena=engine.a;
        for(auto i:*bucket){
            const auto& rule=engine.code[i];
            const auto& first=rule.tests.front();
            for(size_t j=0;j<job.count;++j)regs[first.other+j]=job.input[j];
            if(!rule.match_from(arena,regs,1))continue;
            auto& p=job.proposal;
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
            p.matched=true;return;
        }
    }
    void worker(size_t index){
        size_t observed=0;std::unique_lock<std::mutex> lock(mutex);
        for(;;){
            start.wait(lock,[&]{return stopping||generation!=observed;});
            if(stopping)return;
            observed=generation;
            if(index>=width)continue;
            auto& job=(*jobs)[index];
            lock.unlock();
            try{plan(job);}catch(...){job.proposal.error=std::current_exception();}
            lock.lock();
            if(!--remaining)finished.notify_one();
        }
    }
    void stop(){
        {std::lock_guard<std::mutex> lock(mutex);stopping=true;}
        start.notify_all();for(auto& t:workers)t.join();
    }
public:
    StrandPool(const Engine& e,Sym r,size_t count):engine(e),resume(r){
        try{for(size_t i=0;i<count;++i)workers.emplace_back([this,i]{worker(i);});}
        catch(...){stop();throw;}
    }
    ~StrandPool(){stop();}
    void run(std::vector<StrandJob>& batch){
        std::unique_lock<std::mutex> lock(mutex);
        jobs=&batch;width=remaining=batch.size();++generation;start.notify_all();
        finished.wait(lock,[&]{return remaining==0;});
        // Inactive workers consult width, not the batch pointer.
        jobs=nullptr;
    }
};
