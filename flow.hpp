#pragma once
// Flow nodes form an append-only DAG. A run evaluates only the target's
// ancestors; ready dirty nodes form automatic batches, cached clean nodes
// are skipped. Publication of caches occurs after a complete successful run.
class Flow {
    Slots& s;BatchExecutor batch;
    struct NodeDef {std::string name,slot;Sym tag=0;std::vector<size_t> deps;Id cached=NONE;std::vector<Id> inputs;size_t revision=SIZE_MAX;bool typed=false;};
    std::vector<NodeDef> nodes;
    std::unordered_map<std::string,size_t> ids;
public:
    size_t evaluated=0,reused=0,waves=0;
    explicit Flow(Slots& slots):s(slots),batch(slots.e){}
    size_t lookup(const std::string& n)const{auto it=ids.find(n);if(it==ids.end())throw std::runtime_error("unknown flow node "+n);return it->second;}
    void source(const std::string& n,const std::string& slot){
        if(ids.count(n)||nodes.size()>=10000)throw std::runtime_error("invalid flow node");
        s.get(slot);ids[n]=nodes.size();nodes.push_back({n,slot,0,{},NONE,{},SIZE_MAX});
    }
    void node(const std::string& n,Sym tag,const std::vector<std::string>& deps){
        if(ids.count(n)||nodes.size()>=10000||deps.size()>4)throw std::runtime_error("invalid flow node");
        std::vector<size_t> d;for(auto& dep:deps)d.push_back(lookup(dep));
        ids[n]=nodes.size();nodes.push_back({n,"",tag,std::move(d),NONE,{},SIZE_MAX});
    }
    Id run(const std::string& name,LanePool& lanes){
        auto target=lookup(name);size_t n=target+1;std::vector<bool> needed(n);needed[target]=true;
        for(size_t i=n;i>0;--i)if(needed[i-1])for(auto d:nodes[i-1].deps)needed[d]=true;
        std::vector<Id> result(n,NONE);std::vector<std::vector<Id>> inputs(n);
        std::vector<size_t> level(n);size_t max_level=0;
        for(size_t i=0;i<n;++i)if(needed[i]){
            for(auto dep:nodes[i].deps)level[i]=std::max(level[i],level[dep]+1);
            max_level=std::max(max_level,level[i]);
        }
        std::vector<std::vector<size_t>> layers(max_level+1);
        for(size_t i=0;i<n;++i)if(needed[i])layers[level[i]].push_back(i);
        evaluated=reused=waves=0;
        for(auto& layer:layers){
            std::vector<Id> jobs;std::vector<size_t> destinations;
            for(auto i:layer){
                auto& node=nodes[i];
                if(!node.slot.empty()){result[i]=s.get(node.slot);continue;}
                for(auto dep:node.deps)inputs[i].push_back(result[dep]);
                if(node.cached!=NONE&&node.revision==s.e.code.size()&&node.typed==s.e.intrinsics&&node.inputs==inputs[i]){result[i]=node.cached;++reused;continue;}
                jobs.push_back(s.e.a.make(node.tag,inputs[i]));destinations.push_back(i);
            }
            if(!jobs.empty()){
                auto values=batch.apply(jobs,lanes);++waves;evaluated+=jobs.size();
                for(size_t j=0;j<values.size();++j)result[destinations[j]]=values[j];
            }
        }
        for(size_t i=0;i<n;++i)if(needed[i]){
            nodes[i].cached=result[i];nodes[i].inputs=std::move(inputs[i]);nodes[i].revision=s.e.code.size();nodes[i].typed=s.e.intrinsics;
        }
        return result[target];
    }
    Id get(const std::string& name)const{auto id=nodes[lookup(name)].cached;if(id==NONE)throw std::runtime_error("flow node not evaluated");return id;}
    std::vector<Id> roots()const{
        std::vector<Id> out;for(auto& node:nodes){if(node.cached!=NONE)out.push_back(node.cached);out.insert(out.end(),node.inputs.begin(),node.inputs.end());}return out;
    }
    void clear(){nodes.clear();ids.clear();}
    std::string summary()const{return "flow evaluated="+std::to_string(evaluated)+" reused="+std::to_string(reused)+" batches="+std::to_string(waves);}
};
inline Id fold(Engine& e,const std::vector<Id>& items,Sym tag,Id seed,bool resolved=false){
    Id acc=resolved?e.normalize(seed):seed;for(auto item:items){Id input[]={acc,item};auto result=e.rewrite(e.a.make(tag,input,2));if(!result)throw std::runtime_error("fold rule did not match");acc=resolved?e.normalize(*result):*result;}return acc;
}
