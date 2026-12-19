#pragma once
// A bounded private overlay for each distinct input. Only final outputs are
// imported after all stages, eliminating global intermediate allocations.
class FusedBatch {
    Engine& e;
    struct Job{DepthOverlay overlay;Id output=NONE;std::exception_ptr error;explicit Job(Engine& e):overlay(e){}};
    std::vector<std::unique_ptr<Job>> jobs;
    std::vector<size_t> indices;
public:
    explicit FusedBatch(Engine& e):e(e){}
    void plan(const std::vector<Id>& input,size_t rounds,LanePool& lanes){
        if(input.size()>1000000||rounds>1000||e.intrinsics)throw std::runtime_error("unsupported fused batch");
        jobs.clear();indices.clear();std::unordered_map<Id,size_t> seen;std::vector<Id> roots;
        for(auto id:input){if(!e.a.valid(id))throw std::runtime_error("invalid batch root");auto ins=seen.emplace(id,jobs.size());if(ins.second){jobs.push_back(std::make_unique<Job>(e));roots.push_back(id);}indices.push_back(ins.first->second);}
        lanes.run(jobs.size(),[&](size_t j){
            auto& job=*jobs[j];
            try{Id root=roots[j];for(size_t r=0;r<rounds;++r){
                auto next=job.overlay.rewrite(root);if(!next)break;root=*next;
                if(job.overlay.nodes.size()>65536)throw std::runtime_error("fused overlay budget");
            }job.output=root;}catch(...){job.error=std::current_exception();}
        });
    }
    Id get(size_t i){
        auto& job=*jobs.at(indices.at(i));if(job.error)std::rethrow_exception(job.error);
        if(job.output&StrandProposal::LOCAL){DepthResult r;r.value=job.output;r.bindings.fill(NONE);job.overlay.import(r,e.a);job.output=r.value;}
        return job.output;
    }
    std::vector<Id> results(){std::vector<Id> out;out.reserve(indices.size());for(size_t i=0;i<indices.size();++i)out.push_back(get(i));return out;}
};
