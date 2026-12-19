#pragma once
// Named branches capture immutable slot roots and version stamps. Merge
// validates every changed slot before publishing any of them.
class StateBank {
    Slots& slots;
    struct Entry{Id original,current;uint64_t version;};
    std::map<std::string,std::map<std::string,Entry>> branches;
    std::map<std::string,Id> pins;
    std::map<std::string,std::vector<Id>> regions;
    std::map<std::string,size_t> region_limits;
    struct Shared{Id id;uint64_t hash;};
    std::unordered_map<uint64_t,std::vector<Id>> interned;
    size_t revision=0;
public:
    explicit StateBank(Slots& s):slots(s){}
    std::vector<Id> roots()const{
        std::vector<Id> out;
        for(auto& b:branches)for(auto& e:b.second){out.push_back(e.second.original);out.push_back(e.second.current);}
        for(auto& p:pins)out.push_back(p.second);
        for(auto& r:regions)out.insert(out.end(),r.second.begin(),r.second.end());
        return out;
    }
    void pin(const std::string& name,Id id){if(!slots.e.a.valid(id))throw std::runtime_error("invalid pin");pins[name]=id;}
    void unpin(const std::string& name){if(!pins.erase(name))throw std::runtime_error("unknown pin");}
    void region_limit(const std::string& name,size_t n){if(!n||regions[name].size()>n)throw std::runtime_error("region root budget");region_limits[name]=n;}
    void region(const std::string& name,Id id){if(!slots.e.a.valid(id))throw std::runtime_error("invalid region root");if(regions[name].size()>=(region_limits.count(name)?region_limits.at(name):100000))throw std::runtime_error("region root budget");regions[name].push_back(id);}
    void release(const std::string& name){if(!regions.erase(name))throw std::runtime_error("unknown region");region_limits.erase(name);}
    void branch(const std::string& name,const std::vector<std::string>& names){
        if(branches.count(name)||names.size()>1024)throw std::runtime_error("invalid branch");
        std::map<std::string,Entry> b;
        for(auto& n:names){Id id=slots.get(n);if(!b.emplace(n,Entry{id,id,slots.version(n)}).second)throw std::runtime_error("duplicate branch slot");}
        branches.emplace(name,std::move(b));
    }
    Id get(const std::string& b,const std::string& s)const{return branches.at(b).at(s).current;}
    void set(const std::string& b,const std::string& s,Id id){
        if(!slots.e.a.valid(id))throw std::runtime_error("invalid branch root");
        branches.at(b).at(s).current=id;
    }
    void apply(const std::string& b,const std::string& s){Id id=get(b,s);set(b,s,slots.e.normalize(id));}
    bool merge(const std::string& name){
        auto& b=branches.at(name);std::vector<std::string> names;std::vector<Id> values;
        // Check the complete read set, not just writes: branch computations
        // may depend on any captured slot.
        for(auto& pair:b)if(slots.version(pair.first)!=pair.second.version)return false;
        for(auto& pair:b)if(!slots.e.a.equal(pair.second.original,pair.second.current)){names.push_back(pair.first);values.push_back(pair.second.current);}
        slots.commit(names,values.data());branches.erase(name);return true;
    }
    void discard(const std::string& name){if(!branches.erase(name))throw std::runtime_error("unknown branch");}
    uint64_t hash(Id root)const{
        auto& a=slots.e.a;std::unordered_map<Id,uint64_t> memo;
        auto rec=[&](auto&& self,Id id,size_t depth)->uint64_t{
            if(depth>512)throw std::runtime_error("structural hash depth limit");
            auto it=memo.find(id);if(it!=memo.end())return it->second;
            auto& n=a.nodes.at(id);uint64_t h=policy_hash(n.tag,n.arity);
            for(size_t i=0;i<n.arity;++i)h=policy_hash(h,self(self,n.args[i],depth+1));
            memo.emplace(id,h);return h;
        };return rec(rec,root,0);
    }
    Id intern(Id id){
        auto& a=slots.e.a;
        if(revision!=a.collections){interned.clear();revision=a.collections;}
        auto h=hash(id);auto& bucket=interned[h];
        for(auto existing:bucket)if(a.valid(existing)&&a.equal(existing,id))return existing;
        if(interned.size()>65536){interned.clear();return id;}
        bucket.push_back(id);return id;
    }
};
