#pragma once
// Flat bulk data, independent of Frontier task metadata. Each item receives
// exactly one ordered root rewrite. Immutable identical inputs share a result.
struct BatchStats {
    size_t items=0,unique=0,matched=0,tiles=0,native_calls=0,native_chunks=0;
};
class BatchExecutor {
    Engine& e;
    static constexpr size_t CHUNK=16,MAX_NATIVE_RULES=512,MAX_GROUPS=128;
    static constexpr size_t TILE=256,BLOCK=8192;
    struct Group {
        std::vector<size_t> rules;
        // Chunks of contiguous source-priority rules.
        std::vector<std::unique_ptr<NativeProgram>> native;
        bool attempted=false;size_t seen=0;
    };
    std::unordered_map<uint32_t,std::unique_ptr<Group>> groups;
    std::unordered_map<const std::vector<size_t>*,std::unique_ptr<Group>> path_groups;
    size_t revision=SIZE_MAX,native_cache_chunks=0,native_cache_bytes=0,invocation=0;
    struct Item {Id root,result=NONE;const Group* group=nullptr;bool matched=false;};
    struct Tile {
        std::vector<Node> staged;
        std::exception_ptr error;
        size_t calls=0;
    };
    Group make_group(const Node& n)const{
        Group g;
        const auto* bucket=e.lookup(n.tag,n.arity);
        if(e.wildcards.empty()){if(bucket)g.rules=*bucket;return g;}
        size_t i=0,j=0;
        while((bucket&&i<bucket->size())||j<e.wildcards.size()){
            size_t id=(j==e.wildcards.size()||(bucket&&i<bucket->size()&&(*bucket)[i]<e.wildcards[j]))?(*bucket)[i++]:e.wildcards[j++];
            g.rules.push_back(id);
        }
        return g;
    }
    void prepare(const std::vector<Group*>& pending,LanePool& lanes){
        if(!e.native_enabled)return;
        struct Request {Group* group;size_t offset;};
        std::vector<Request> requests;
        for(auto* g:pending){
            if(g->attempted)continue;
            g->attempted=true;
            if(g->rules.empty()||g->rules.size()>MAX_NATIVE_RULES)continue;
            g->native.resize((g->rules.size()+CHUNK-1)/CHUNK);
            for(size_t i=0;i<g->native.size();++i){
                if(native_cache_chunks+requests.size()>=128)break;
                requests.push_back({g,i});
            }
        }
        if(requests.empty())return;
        std::vector<std::vector<uint8_t>> emitted(requests.size());
        lanes.run(requests.size(),[&](size_t i){
            try{
                auto r=requests[i];std::vector<const CompiledRule*> rules;
                const size_t start=r.offset*CHUNK;
                for(size_t j=start;j<std::min(start+CHUNK,r.group->rules.size());++j)rules.push_back(&e.code[r.group->rules[j]]);
                emitted[i]=NativeProgram::emit_many(rules,false,false);
            }catch(...){/* portable fallback */}
        });
        try{
            size_t bytes=native_cache_bytes;
            for(auto& chunk:emitted){
                size_t aligned=(chunk.size()+15)&~size_t(15);
                if(aligned>8*1024*1024-bytes)chunk.clear();else bytes+=aligned;
            }
            auto installed=NativeProgram::install_batch(emitted);
            for(size_t i=0;i<requests.size();++i)if(installed[i]){
                auto r=requests[i];native_cache_bytes+=(installed[i]->size+15)&~size_t(15);++native_cache_chunks;
                r.group->native[r.offset]=std::move(installed[i]);++stats.native_chunks;
            }
        }catch(...){/* portable fallback */}
    }
    void plan(Item& item,Tile& tile,std::array<Id,MAX_REGS>& regs,NativeContext& ctx,bool use_native)const{
        const Arena& arena=e.a;
        item.result=item.root;
        auto portable=[&](size_t id){
            const auto& rule=e.code[id];regs[0]=item.root;
            if(!rule.match_from(arena,regs,0))return false;
            for(const auto& b:rule.builds){
                if(b.constant!=NONE){regs[b.dest]=b.constant;continue;}
                Node n{b.tag,b.arity,{}};
                for(size_t k=0;k<b.arity;++k)n.args[k]=regs[b.args[k]];
                regs[b.dest]=StrandProposal::LOCAL|static_cast<Id>(tile.staged.size());tile.staged.push_back(n);
            }
            item.result=regs[rule.result];item.matched=true;return true;
        };
        if(!item.group){
            const auto& n=arena.nodes[item.root];const auto* bucket=e.lookup(n.tag,n.arity);
            size_t i=0,j=0;
            while((bucket&&i<bucket->size())||j<e.wildcards.size()){
                size_t id=(j==e.wildcards.size()||(bucket&&i<bucket->size()&&(*bucket)[i]<e.wildcards[j]))?(*bucket)[i++]:e.wildcards[j++];
                if(portable(id))return;
            }
            return;
        }
        const auto& g=*item.group;
        if(!use_native||g.native.empty()){for(auto id:g.rules)if(portable(id))return;return;}
        for(size_t k=0;k<g.native.size();++k){
            if(g.native[k]){
                regs[0]=item.root;++tile.calls;
                Id out=g.native[k]->call(&ctx);
                if(ctx.error)std::rethrow_exception(ctx.error);
                if(out!=NONE){item.result=out;item.matched=true;return;}
            }else for(size_t j=k*CHUNK;j<std::min((k+1)*CHUNK,g.rules.size());++j)if(portable(g.rules[j]))return;
        }
    }
public:
    static constexpr size_t MAX_ITEMS=1000000;
    BatchStats stats;
    explicit BatchExecutor(Engine& engine):e(engine){}
    struct Collaboration {
        struct alignas(64) Work {size_t tiles=0,items=0,native_calls=0;};
        std::array<BatchExecutor*,8> agents{};
        std::array<Work,8> work{};
        size_t count=0;
    };
    std::vector<Id> apply(const std::vector<Id>& input,LanePool& lanes,Collaboration* team=nullptr){
        if(input.size()>MAX_ITEMS)throw std::runtime_error("batch item budget exceeded");
        stats={};stats.items=input.size();
        if(team)team->work={};
        if(input.empty())return {};
        if(e.intrinsics){std::vector<Id> out;out.reserve(input.size());for(auto id:input){auto result=e.rewrite(id);out.push_back(result.value_or(id));if(result)++stats.matched;}stats.unique=input.size();return out;}
        if(revision!=e.code.size()){groups.clear();path_groups.clear();native_cache_chunks=native_cache_bytes=0;revision=e.code.size();}
        // Exact ID deduplication: no structural hashing/equality needed, and
        // one dense index supports ordered scattering without a per-item map.
        std::vector<Id> index(e.a.nodes.size(),NONE);
        std::vector<Item> items;items.reserve(std::min(input.size(),e.a.nodes.size()));
        for(auto root:input){
            if(!e.a.valid(root))throw std::runtime_error("invalid batch input");
            if(index[root]==NONE){index[root]=static_cast<Id>(items.size());items.push_back({root});}
        }
        stats.unique=items.size();
        std::optional<AdaptivePolicy::Decision> decision;
        bool use_native=e.backend==Backend::Native;
        size_t active=lanes.size();
        if(e.automatic()){
            size_t cost=0;uint64_t shape=0;
            size_t samples=std::min<size_t>(items.size(),8);
            std::array<uint32_t,8> sampled_keys{};std::array<size_t,8> sampled_costs{};
            for(size_t i=0;i<samples;++i){
                const auto& n=e.a.nodes[items[i*items.size()/samples].root];
                auto k=Engine::key(n.tag,n.arity);shape=policy_hash(shape,k);
                size_t j=0;while(j<i&&sampled_keys[j]!=k)++j;
                sampled_keys[i]=k;sampled_costs[i]=j<i?sampled_costs[j]:e.estimate(n.tag,n.arity);
                cost+=sampled_costs[i];
            }
            cost/=samples;
            uint64_t key=policy_hash(shape,(size_class(items.size())<<12)|(size_class(cost)<<5)|active);
            key=policy_hash(key,size_class(input.size()));
            uint32_t options=strategy_bit(Strategy::Bytecode);
            if(e.native_enabled&&(cost>=8||items.size()>=256))options|=strategy_bit(Strategy::Native);
            if(items.size()>=512&&items.size()*cost>=4096){
                options|=parallel_options(false,active);
                if(e.native_enabled)options|=parallel_options(true,active);
            }
            auto preferred=Strategy::Bytecode;
            if(e.native_enabled&&cost>=16&&items.size()>=32)
                preferred=lane_strategy(true,items.size()>=2048&&items.size()*cost>=32768?active:1);
            else if(items.size()>=2048&&items.size()*cost>=32768)preferred=lane_strategy(false,active);
            decision=e.policy().choose(Family::Batch,key,options,preferred);
            use_native=strategy_native(decision->mode);active=strategy_lanes(decision->mode);
        }
        if(e.backend==Backend::Interpreted){
            for(auto& item:items){auto next=e.rewrite_interpreted(item.root);item.result=next.value_or(item.root);item.matched=bool(next);}
        }else{
            // Cache by root shape. Overflow uses direct read-only indexed
            // dispatch without storing a group per shape.
            std::vector<Group*> pending;++invocation;
            auto mark=[&](Group* g){if(use_native&&!g->attempted&&g->seen!=invocation){g->seen=invocation;pending.push_back(g);}};
            uint32_t previous=UINT32_MAX;const Group* cached=nullptr;bool previous_path=false;
            for(auto& item:items){
                const auto& n=e.a.nodes[item.root];auto key=Engine::key(n.tag,n.arity);
                if(key==previous&&!previous_path){item.group=cached;continue;}
                if(auto selected=e.path_candidates(n)){
                    previous=key;previous_path=true;
                    auto found=path_groups.find(selected);
                    if(found!=path_groups.end()){item.group=found->second.get();mark(found->second.get());continue;}
                    if(groups.size()+path_groups.size()<MAX_GROUPS){
                        auto group=std::make_unique<Group>();group->rules=*selected;item.group=group.get();
                        mark(group.get());path_groups.emplace(selected,std::move(group));continue;
                    }
                    item.group=nullptr;continue;
                }
                previous=key;previous_path=false;
                auto found=groups.find(key);
                if(found!=groups.end()){item.group=cached=found->second.get();mark(found->second.get());continue;}
                if(groups.size()+path_groups.size()>=MAX_GROUPS){item.group=cached=nullptr;continue;}
                auto group=std::make_unique<Group>(make_group(n));item.group=cached=group.get();
                mark(group.get());groups.emplace(key,std::move(group));
            }
            if(use_native)prepare(pending,lanes);
            std::vector<Tile> tiles;
            std::vector<Id> remap;
            // Bound temporary construction to at most 262144 nodes per
            // barrier, even for unusually large replacement expressions.
            size_t builds=1;for(const auto& rule:e.code)builds=std::max(builds,rule.builds.size());
            size_t block=std::min(BLOCK,std::max(TILE,(262144/builds/TILE)*TILE));
            for(size_t begin=0;begin<items.size();begin+=block){
                const size_t end=std::min(begin+block,items.size()),count=(end-begin+TILE-1)/TILE;
                stats.tiles+=count;tiles.resize(count);
                auto execute_tile=[&](size_t t,size_t lane){
                    auto& tile=tiles[t];tile.staged.clear();tile.error=nullptr;tile.calls=0;
                    try{
                        std::array<Id,MAX_REGS> regs;
                        NativeContext ctx{&e.a,e.a.nodes.data(),regs.data(),{},{},{},{},&tile.staged};
                        size_t first=begin+t*TILE,last=std::min(begin+(t+1)*TILE,end);
                        auto* agent=team?team->agents[lane]:this;
                        for(size_t i=first;i<last;++i)agent->plan(items[i],tile,regs,ctx,use_native);
                        if(team){auto& work=team->work[lane];++work.tiles;work.items+=last-first;work.native_calls+=tile.calls;}
                    }catch(...){tile.error=std::current_exception();}
                };
                if(team)lanes.run_lanes(count,execute_tile,std::min(active,team->count));
                else lanes.run(count,[&](size_t t){execute_tile(t,0);},active);
                // Check every lane before importing anything in this block.
                for(auto& tile:tiles)if(tile.error)std::rethrow_exception(tile.error);
                for(size_t t=0;t<count;++t){
                    auto& tile=tiles[t];stats.native_calls+=tile.calls;
                    if(tile.staged.empty())continue;
                    remap.clear();remap.reserve(tile.staged.size());
                    auto resolve=[&](Id id){return id&StrandProposal::LOCAL?remap[id&~StrandProposal::LOCAL]:id;};
                    for(auto& n:tile.staged){
                        std::array<Id,4> args{};
                        for(size_t j=0;j<n.arity;++j)args[j]=resolve(n.args[j]);
                        remap.push_back(e.a.make_hot(n.tag,args.data(),n.arity));
                    }
                    for(size_t i=begin+t*TILE;i<std::min(begin+(t+1)*TILE,end);++i)items[i].result=resolve(items[i].result);
                }
            }
        }
        std::vector<Id> result;result.reserve(input.size());
        for(auto root:input){const auto& item=items[index[root]];result.push_back(item.result);stats.matched+=item.matched;}
        if(decision)e.policy().observe(*decision,items.size());
        return result;
    }
};
class Batches {
    Engine& e;
    size_t total=0;
public:
    // Snapshot payloads expose only a const view. Mutable ownership never
    // leaves Batches; push detaches when a snapshot is shared.
    class Snapshot {
        friend class Batches;
        std::shared_ptr<std::vector<Id>> storage;
        const Arena* owner=nullptr;size_t epoch=SIZE_MAX;
    public:
        explicit Snapshot(std::vector<Id> items):storage(std::make_shared<std::vector<Id>>(std::move(items))){}
        const std::vector<Id>& get()const{return *storage;}
        bool shares(const Snapshot& other)const{return storage==other.storage;}
        const void* identity()const{return storage.get();}
    };
    BatchExecutor executor;
private:
    std::unordered_map<std::string,Snapshot> values;
public:
    explicit Batches(Engine& engine):e(engine),executor(engine){}
    const std::vector<Id>& get(const std::string& name)const{
        auto it=values.find(name);if(it==values.end())throw std::runtime_error("unknown batch "+name);return it->second.get();
    }
    Snapshot snapshot(const std::string& name)const{return values.at(name);}
    void set(const std::string& name,std::vector<Id> items){set_snapshot(name,Snapshot(std::move(items)));}
    void set_snapshot(const std::string& name,Snapshot snapshot){
        const auto& items=snapshot.get();
        auto it=values.find(name);size_t before=it==values.end()?0:it->second.get().size();
        if(items.size()>BatchExecutor::MAX_ITEMS||total-before+items.size()>2000000)throw std::runtime_error("batch storage budget exceeded");
        // A snapshot validated in this unchanged arena epoch needs no
        // second per-handle scan. New/foreign/stale snapshots are validated.
        if(snapshot.owner!=&e.a||snapshot.epoch!=e.a.collections){
            for(auto id:items)if(!e.a.valid(id))throw std::runtime_error("invalid batch item");
            snapshot.owner=&e.a;snapshot.epoch=e.a.collections;
        }
        size_t after=items.size();values.insert_or_assign(name,std::move(snapshot));total=total-before+after;
    }
    void ensure_capacity(const std::vector<std::pair<std::string,size_t>>& outputs)const{
        size_t next=total;std::set<std::string> names;
        for(const auto& output:outputs){
            if(!names.insert(output.first).second)throw std::runtime_error("duplicate batch destination");
            auto it=values.find(output.first);if(it!=values.end())next-=it->second.get().size();
        }
        for(const auto& output:outputs){
            if(output.second>BatchExecutor::MAX_ITEMS||output.second>2000000-next)throw std::runtime_error("batch storage budget exceeded");
            next+=output.second;
        }
    }
    void set_many(std::vector<std::pair<std::string,Snapshot>> outputs){
        size_t next=total;std::set<std::string> names;
        for(auto& output:outputs){
            if(!names.insert(output.first).second)throw std::runtime_error("duplicate batch destination");
            auto it=values.find(output.first);if(it!=values.end())next-=it->second.get().size();
        }
        std::set<const void*> verified;
        for(auto& output:outputs){
            auto& snapshot=output.second;const auto& items=snapshot.get();
            if(items.size()>BatchExecutor::MAX_ITEMS||items.size()>2000000-next)throw std::runtime_error("batch storage budget exceeded");
            next+=items.size();
            if(snapshot.owner!=&e.a||snapshot.epoch!=e.a.collections){
                if(verified.insert(snapshot.identity()).second)for(auto id:items)if(!e.a.valid(id))throw std::runtime_error("invalid batch item");
                snapshot.owner=&e.a;snapshot.epoch=e.a.collections;
            }
        }
        // Reserve all storage and create new names before replacing old ones.
        std::vector<size_t> inserted;inserted.reserve(outputs.size());
        values.reserve(values.size()+outputs.size());
        try{for(size_t i=0;i<outputs.size();++i)if(!values.count(outputs[i].first)){
            values.emplace(outputs[i].first,outputs[i].second);inserted.push_back(i);
        }}catch(...){for(auto i:inserted)values.erase(outputs[i].first);throw;}
        for(auto& output:outputs)values.at(output.first)=std::move(output.second);
        total=next;
    }
    void push(const std::string& name,Id item){
        if(!e.a.valid(item))throw std::runtime_error("invalid batch item");
        auto it=values.find(name);if(it==values.end())throw std::runtime_error("unknown batch "+name);
        if(it->second.get().size()==BatchExecutor::MAX_ITEMS||total==2000000)throw std::runtime_error("batch storage budget exceeded");
        if(!it->second.storage.unique())it->second.storage=std::make_shared<std::vector<Id>>(it->second.get());
        it->second.storage->push_back(item);++total;
    }
    void replace(const std::string& name,size_t index,Id item){
        auto it=values.find(name);if(it==values.end())throw std::runtime_error("unknown batch "+name);
        if(!e.a.valid(item)||index>=it->second.get().size())throw std::runtime_error("invalid batch replacement");
        if(it->second.get()[index]==item)return;
        if(!it->second.storage.unique())it->second.storage=std::make_shared<std::vector<Id>>(it->second.get());
        (*it->second.storage)[index]=item;
    }
    void drop(const std::string& name){
        auto it=values.find(name);if(it==values.end())throw std::runtime_error("unknown batch "+name);total-=it->second.get().size();values.erase(it);
    }
    void apply(const std::string& source,const std::string& dest,LanePool& lanes){
        auto result=executor.apply(get(source),lanes);set(dest,std::move(result));
    }
    std::vector<Id> roots()const{
        std::vector<Id> ids;ids.reserve(total);
        for(const auto& item:values)ids.insert(ids.end(),item.second.get().begin(),item.second.get().end());
        return ids;
    }
    std::string describe(const std::string& name,size_t limit=32)const{
        const auto& items=get(name);std::string out=name+" size="+std::to_string(items.size())+" [";
        for(size_t i=0;i<std::min(limit,items.size());++i){if(i)out+=", ";out+=e.a.show(items[i]);}
        if(items.size()>limit)out+=(limit?", ...":"...");
        return out+"]";
    }
    std::string stats()const{
        const auto& s=executor.stats;
        return "batch items="+std::to_string(s.items)+" unique="+std::to_string(s.unique)+" matched="+std::to_string(s.matched)+
            " tiles="+std::to_string(s.tiles)+" native_calls="+std::to_string(s.native_calls)+" new_native_chunks="+std::to_string(s.native_chunks);
    }
};
