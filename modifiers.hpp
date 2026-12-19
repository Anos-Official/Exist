#pragma once
#include <list>
// Modifiers are controller-owned, local execution units. They exchange
// immutable packets, never mutable arena pointers or external host capabilities.
struct ModifierPacket {
    std::variant<Id,Batches::Snapshot,DataBank::Ref> value;
    size_t bytes;
    explicit ModifierPacket(Id id):value(id),bytes(sizeof(Id)){}
    explicit ModifierPacket(Batches::Snapshot batch):value(std::move(batch)),bytes(std::get<Batches::Snapshot>(value).get().size()*sizeof(Id)){}
    explicit ModifierPacket(DataBank::Ref data):value(std::move(data)),bytes(DataBank::payload_bytes(std::get<DataBank::Ref>(value))){}
    void roots(std::vector<Id>& out)const{
        if(auto id=std::get_if<Id>(&value))out.push_back(*id);
        else if(auto batch=std::get_if<Batches::Snapshot>(&value))out.insert(out.end(),batch->get().begin(),batch->get().end());
    }
};
enum class ModifierRole {Worker,Banker,Porter,Director};
struct ModifierWorker {
    Batches& batches;Frontier& frontier;
    std::unique_ptr<BatchExecutor> local;
    size_t jobs=0,items=0,broadcasts=0,shared_tiles=0,shared_items=0;
    ModifierWorker(Batches& b,Frontier& f,bool independent=false):batches(b),frontier(f){if(independent)local=std::make_unique<BatchExecutor>(f.e);}
    BatchExecutor& executor(){return local?*local:batches.executor;}
    ModifierPacket execute(const ModifierPacket& packet,BatchExecutor::Collaboration* team=nullptr){
        if(auto batch=std::get_if<Batches::Snapshot>(&packet.value)){
            const auto& input=batch->get();
            // Uniform exact-handle batches are a single pure rewrite followed
            // by a contiguous broadcast, avoiding arena-sized dedup tables.
            auto& e=frontier.e;
            if(!e.intrinsics&&input.size()>=256&&std::all_of(input.begin()+1,input.end(),[&](Id id){return id==input.front();})){
                auto result=e.rewrite(input.front());
                auto output=ModifierPacket(Batches::Snapshot(std::vector<Id>(input.size(),result.value_or(input.front()))));
                batches.executor.stats={input.size(),1,result?input.size():0,0,0,0};
                ++jobs;items+=input.size();++broadcasts;return output;
            }
            auto result=executor().apply(input,frontier.pool().lanes,team);if(local)batches.executor.stats=local->stats;
            ++jobs;items+=input.size();return ModifierPacket(Batches::Snapshot(std::move(result)));
        }
        if(auto id=std::get_if<Id>(&packet.value)){
            auto result=executor().apply({*id},frontier.pool().lanes);if(local)batches.executor.stats=local->stats;
            ++jobs;++items;return ModifierPacket(result.front());
        }
        throw std::runtime_error("Worker requires term or batch packet");
    }
    void field_map(DataBank& data,const std::string& src,const std::string& dest,const std::string& op,int64_t scalar){
        auto n=data.as<DataBank::Field>(src).cells.size();
        data.map(src,dest,op,scalar,frontier.pool().lanes);++jobs;items+=n;
    }
    void field_zip(DataBank& data,const std::string& x,const std::string& y,const std::string& dest,const std::string& op){
        auto n=data.as<DataBank::Field>(x).cells.size();
        data.zip(x,y,dest,op,frontier.pool().lanes);++jobs;items+=n;
    }
    void float_map(DataBank& data,const std::string& src,const std::string& dest,const std::string& op,double scalar,const std::string& other){
        auto n=data.as<FloatField>(src).cells.size();
        data.float_map(src,dest,op,scalar,frontier.pool().lanes,other);++jobs;items+=n;
    }
};
struct ModifierBanker {
    static constexpr size_t LIMIT=64*1024*1024,MAX_KEYS=4096;
    Engine& engine;
    std::unordered_map<std::string,ModifierPacket> stored;
    size_t bytes=0,writes=0,reads=0,hits=0,misses=0;
    struct Memo {Id input=NONE,output=NONE;};
    std::array<Memo,4096> memo{};
    size_t revision=SIZE_MAX,epoch=SIZE_MAX;
    struct BatchMemo {Batches::Snapshot input,output;BatchStats stats;size_t revision,epoch;};
    std::optional<BatchMemo> batch_memo;
    size_t batch_hits=0,batch_misses=0;
    std::optional<Batches::Snapshot> lookup_batch(const Batches::Snapshot& input,BatchStats& stats){
        if(batch_memo&&(batch_memo->revision!=engine.rules.size()||batch_memo->epoch!=engine.a.collections))batch_memo.reset();
        if(!engine.intrinsics&&batch_memo&&batch_memo->input.shares(input)){
            ++batch_hits;stats=batch_memo->stats;stats.native_calls=stats.native_chunks=stats.tiles=0;return batch_memo->output;
        }
        ++batch_misses;return {};
    }
    void remember_batch(const Batches::Snapshot& input,const Batches::Snapshot& output,BatchStats stats){
        if(!engine.intrinsics)batch_memo=BatchMemo{input,output,stats,engine.rules.size(),engine.a.collections};
    }
    explicit ModifierBanker(Engine& e):engine(e){}
    void store(const std::string& name,ModifierPacket packet){
        auto it=stored.find(name);size_t before=it==stored.end()?0:it->second.bytes;
        if((it==stored.end()&&stored.size()>=MAX_KEYS)||packet.bytes>LIMIT-(bytes-before))throw std::runtime_error("Banker storage budget");
        auto after=packet.bytes;
        stored.insert_or_assign(name,std::move(packet));bytes=bytes-before+after;++writes;
    }
    ModifierPacket load(const std::string& name){auto result=stored.at(name);++reads;return result;}
    void drop(const std::string& name){auto it=stored.find(name);if(it==stored.end())throw std::runtime_error("unknown Banker key");bytes-=it->second.bytes;stored.erase(it);}
    void clear_memo(){for(auto& entry:memo)entry.input=NONE;revision=engine.rules.size();epoch=engine.a.collections;}
    // Explicit memo requests may reuse immutable results. The memo is weak:
    // collection or new rules invalidate the entire table before another read.
    // Intrinsics bypass it, so toggling typed evaluation cannot stale results.
    Id transform(Id root){
        if(!engine.a.valid(root))throw std::runtime_error("invalid Banker input");
        if(engine.intrinsics){++misses;return engine.rewrite(root).value_or(root);}
        if(revision!=engine.rules.size()||epoch!=engine.a.collections)clear_memo();
        auto& slot=memo[root%memo.size()];
        if(slot.input==root){++hits;return slot.output;}
        ++misses;auto result=engine.rewrite(root).value_or(root);slot={root,result};return result;
    }
    void roots(std::vector<Id>& out)const{for(const auto& entry:stored)entry.second.roots(out);}
};
struct ModifierPorter {
    Slots& slots;Batches& batches;DataBank& data;
    size_t transfers=0,bytes=0;
    ModifierPorter(Slots& s,Batches& b,DataBank& d):slots(s),batches(b),data(d){}
    void copy_data(const std::string& src,const std::string& dest){
        auto ref=data.get(src);auto size=DataBank::payload_bytes(ref);
        data.copy(src,dest);++transfers;bytes+=size;
    }
    void publish(const std::string& dest,const ModifierPacket& packet){
        if(auto term=std::get_if<Id>(&packet.value))slots.set(dest,*term);
        else if(auto batch=std::get_if<Batches::Snapshot>(&packet.value))batches.set_snapshot(dest,*batch);
        else data.publish(dest,std::get<DataBank::Ref>(packet.value));
        ++transfers;bytes+=packet.bytes;
    }
};
struct ModifierDirector {
    static constexpr size_t MAX_QUEUE=4096,MAX_ROUTES=4096,MAX_BYTES=64*1024*1024;
    struct Route{ModifierRole role;std::string target,next;};
    struct Event{std::string topic;ModifierPacket packet;};
    std::unordered_map<std::string,Route> routes;
    std::list<Event> queue;
    size_t bytes=0,delivered=0,emitted=0,automatic_jobs=0,routed_jobs=0;
    void route(const std::string& topic,Route destination){
        if(routes.size()>=MAX_ROUTES&&!routes.count(topic))throw std::runtime_error("Director route budget");
        routes.insert_or_assign(topic,std::move(destination));
    }
    void emit(const std::string& topic,ModifierPacket packet){
        if(!routes.count(topic))throw std::runtime_error("unknown Director route "+topic);
        if(queue.size()>=MAX_QUEUE||packet.bytes>MAX_BYTES-bytes)throw std::runtime_error("Director queue budget");
        auto size=packet.bytes;queue.push_back({topic,std::move(packet)});bytes+=size;++emitted;
    }
    bool cancel(){if(queue.empty())return false;bytes-=queue.front().packet.bytes;queue.pop_front();return true;}
    void roots(std::vector<Id>& out)const{for(const auto& event:queue)event.packet.roots(out);}
};
// Bounded reusable unit pools. All execution/publication occurs at controller
// safe points; retirement never destroys live named storage or a pending event.
template<class Unit> struct ModifierPool {
    struct Entry{std::unique_ptr<Unit> unit;size_t last=0;};
    std::array<Entry,8> entries;
    size_t created=0,retired=0,peak=0,cursor=0;
    size_t count()const{size_t n=0;for(const auto& entry:entries)n+=bool(entry.unit);return n;}
    template<class Factory> Unit& get(size_t i,size_t clock,Factory&& factory){
        auto& entry=entries.at(i);
        if(!entry.unit){entry.unit=factory(i);++created;peak=std::max(peak,count());}
        entry.last=clock;return *entry.unit;
    }
    template<class Factory> void grow(size_t n,size_t clock,Factory&& factory){
        for(size_t i=0;i<n;++i)if(!entries[i].unit)get(i,clock,factory);
    }
    template<class Factory> Unit& pick(size_t n,size_t clock,Factory&& factory){
        grow(n,clock,factory);return get(cursor++%n,clock,factory);
    }
    template<class Safe> void trim(size_t clock,bool force,Safe&& safe){
        for(size_t i=entries.size();i-->0;){
            auto& entry=entries[i];
            if(entry.unit&&(force||clock-entry.last>=16)&&safe(i,*entry.unit)){entry.unit.reset();++retired;}
        }
    }
};
class Modifiers {
    Slots& slots;Frontier& frontier;Batches& batches;DataBank& data;
    ModifierPool<ModifierWorker> workers_;
    ModifierPool<ModifierBanker> bankers_;
    ModifierPool<ModifierPorter> porters_;
    ModifierPool<ModifierDirector> directors_;
    size_t clock=0,automatic_jobs=0,cache_hits=0;
    size_t team_runs=0,team_peak=0,pipeline_waves=0,pipeline_peak=0,queued_items=0;
    struct PendingPipeline {std::string name,dest;Batches::Snapshot input;};
    std::deque<PendingPipeline> pending;
    static constexpr size_t MAX_PIPELINES=256,MAX_PENDING_ITEMS=2000000;
    size_t width(size_t pressure,size_t divisor)const{return std::min<size_t>(frontier.worker_limit,std::max<size_t>(1,(pressure+divisor-1)/divisor));}
    auto worker_factory(){return [&](size_t i){return std::make_unique<ModifierWorker>(batches,frontier,i!=0);};}
    auto banker_factory(){return [&](size_t){return std::make_unique<ModifierBanker>(slots.e);};}
    auto porter_factory(){return [&](size_t){return std::make_unique<ModifierPorter>(slots,batches,data);};}
    auto director_factory(){return [](size_t){return std::make_unique<ModifierDirector>();};}
    ModifierPacket execute_team(const Batches::Snapshot& input,size_t demand){
        auto& leader=workers_.pick(demand,clock,worker_factory());
        // Small identical workloads retain the broadcast path. Other large
        // tasks share the leader's immutable dispatch plan across agents.
        size_t n=width(input.get().size(),2048);
        if(n<2||slots.e.intrinsics||slots.e.backend==Backend::Interpreted)return leader.execute(ModifierPacket(input));
        workers_.grow(n,clock,worker_factory());
        BatchExecutor::Collaboration team;
        std::array<ModifierWorker*,8> units{};
        units[0]=&leader;team.agents[0]=&leader.executor();team.count=1;
        for(size_t i=0;i<n&&team.count<n;++i){
            auto& unit=workers_.get(i,clock,worker_factory());
            if(&unit!=&leader){units[team.count]=&unit;team.agents[team.count++]=&unit.executor();}
        }
        auto packet=leader.execute(ModifierPacket(input),&team);
        size_t participating=0;
        for(size_t i=0;i<team.count;++i)if(team.work[i].tiles){
            ++participating;units[i]->shared_tiles+=team.work[i].tiles;units[i]->shared_items+=team.work[i].items;
            if(i){++units[i]->jobs;units[i]->items+=team.work[i].items;}
        }
        if(participating>1){++team_runs;team_peak=std::max(team_peak,participating);}
        return packet;
    }
    ModifierBanker* find_bank(const std::string& name){
        for(size_t i=0;i<bankers_.entries.size();++i)if(auto& entry=bankers_.entries[i];entry.unit&&entry.unit->stored.count(name)){entry.last=clock;return entry.unit.get();}
        return nullptr;
    }
public:
    bool automatic;
    Modifiers(Slots& s,Frontier& f,Batches& b,DataBank& d):slots(s),frontier(f),batches(b),data(d),automatic(s.e.automatic()){}
    ModifierWorker& worker(){return workers_.get(0,clock,worker_factory());}
    ModifierBanker& banker(){return bankers_.get(0,clock,banker_factory());}
    ModifierPorter& porter(){return porters_.get(0,clock,porter_factory());}
    ModifierDirector& director(){return directors_.get(0,clock,director_factory());}
    std::array<size_t,4> counts()const{return {workers_.count(),bankers_.count(),porters_.count(),directors_.count()};}
    // Age idle units by logical instruction count, not wall-clock time.
    // Named keys migrate to the primary banker before secondary eviction.
    void maintenance(bool force=false){
        ++clock;
        workers_.trim(clock,force,[](size_t,auto&){return true;});
        porters_.trim(clock,force,[](size_t,auto&){return true;});
        directors_.trim(clock,force,[](size_t,auto& d){return d.queue.empty()&&d.routes.empty();});
        bankers_.trim(clock,force,[&](size_t i,auto& bank){
            if(bank.stored.empty())return true;
            if(!i)return false;
            auto& primary=banker();
            primary.stored.reserve(primary.stored.size()+bank.stored.size());
            primary.stored.merge(bank.stored);primary.bytes+=bank.bytes;bank.bytes=0;
            return bank.stored.empty();
        });
    }
    ModifierPacket capture(const std::string& kind,const std::string& name)const{
        if(kind=="slot")return ModifierPacket(slots.get(name));
        if(kind=="batch")return ModifierPacket(batches.snapshot(name));
        if(kind=="data")return ModifierPacket(data.get(name));
        throw std::runtime_error("expected slot, batch or data");
    }
    void store(const std::string& name,ModifierPacket packet,size_t pressure=1){
        size_t bytes=0,keys=0;for(auto& entry:bankers_.entries)if(entry.unit){bytes+=entry.unit->bytes;keys+=entry.unit->stored.size();}
        auto* existing=find_bank(name);size_t before=existing?existing->stored.at(name).bytes:0;
        if((!existing&&keys>=ModifierBanker::MAX_KEYS)||packet.bytes>ModifierBanker::LIMIT-(bytes-before))throw std::runtime_error("Banker storage budget");
        if(existing){existing->store(name,std::move(packet));return;}
        size_t n=width(std::max(pressure,keys+1),64);
        bankers_.pick(n,clock,banker_factory()).store(name,std::move(packet));
    }
    ModifierPacket load(const std::string& name){auto* bank=find_bank(name);if(!bank)throw std::runtime_error("unknown Banker key");return bank->load(name);}
    void drop(const std::string& name){auto* bank=find_bank(name);if(!bank)throw std::runtime_error("unknown Banker key");bank->drop(name);}
    // Automatic Director -> Banker (probe) -> Worker (if needed) ->
    // Banker (safe result memo) -> Porter (authoritative publication).
    void pipeline(const std::string& src,const std::string& dest){
        auto input=batches.snapshot(src);size_t n=width(input.get().size(),16384);
        auto& d=directors_.pick(n,clock,director_factory());++d.automatic_jobs;
        bankers_.grow(n,clock,banker_factory());
        size_t shard=(reinterpret_cast<uintptr_t>(input.identity())>>4)%n;
        auto& bank=bankers_.get(shard,clock,banker_factory());
        std::optional<Batches::Snapshot> output;
        if(slots.e.automatic())output=bank.lookup_batch(input,batches.executor.stats);
        if(output)++cache_hits;
        else{
            size_t before=slots.e.a.live();
            auto packet=execute_team(input,n);
            output=std::get<Batches::Snapshot>(packet.value);
            // Only allocation-free actual executions can be automatically
            // memoized, preserving the arena allocation budget semantics.
            if(slots.e.automatic()&&slots.e.a.live()==before)bank.remember_batch(input,*output,batches.executor.stats);
        }
        porters_.pick(n,clock,porter_factory()).publish(dest,ModifierPacket(*output));
        ++automatic_jobs;
    }
    // Queued pipelines capture immutable inputs at submission. Rule revisions
    // are evaluated at pump time. No background thread mutates controller state.
    void enqueue(const std::string& name,const std::string& src,const std::string& dest){
        if(pending.size()>=MAX_PIPELINES)throw std::runtime_error("pipeline queue budget");
        for(const auto& job:pending)if(job.name==name||job.dest==dest)throw std::runtime_error("duplicate pending pipeline name or destination");
        auto input=batches.snapshot(src);size_t n=input.get().size();
        if(n>MAX_PENDING_ITEMS-queued_items)throw std::runtime_error("pipeline input budget");
        pending.push_back({name,dest,std::move(input)});queued_items+=n;
    }
    bool cancel_pipeline(const std::string& name){
        for(auto it=pending.begin();it!=pending.end();++it)if(it->name==name){queued_items-=it->input.get().size();pending.erase(it);return true;}
        return false;
    }
    std::string pipeline_status()const{
        std::string out="pipelines pending="+std::to_string(pending.size())+" items="+std::to_string(queued_items);
        for(const auto& job:pending)out+="\n  "+job.name+" into "+job.dest+" items="+std::to_string(job.input.get().size());
        return out;
    }
    size_t pump_pipelines(size_t budget){
        if(!budget||pending.empty())return 0;
        // Bound each wave to the existing batch budget. Atomic publication is
        // per wave, with unique destinations and submission-order commits.
        size_t count=0,total_items=0;
        while(count<std::min(budget,pending.size())){
            size_t n=pending[count].input.get().size();
            if(n>BatchExecutor::MAX_ITEMS-total_items)break;
            total_items+=n;++count;
        }
        if(!count)return 0;
        std::vector<std::pair<std::string,size_t>> capacities;capacities.reserve(count);
        for(size_t i=0;i<count;++i)capacities.emplace_back(pending[i].dest,pending[i].input.get().size());
        batches.ensure_capacity(capacities);
        size_t n=width(std::max(total_items,count*2048),16384);
        std::vector<std::optional<Batches::Snapshot>> results(count);
        std::vector<ModifierBanker*> banks(count);
        std::vector<size_t> misses;misses.reserve(count);
        for(size_t i=0;i<count;++i){
            auto& input=pending[i].input;
            ++directors_.pick(n,clock,director_factory()).automatic_jobs;
            bankers_.grow(n,clock,banker_factory());
            auto& bank=bankers_.get((reinterpret_cast<uintptr_t>(input.identity())>>4)%n,clock,banker_factory());
            banks[i]=&bank;
            BatchStats cached{};
            if(slots.e.automatic())results[i]=bank.lookup_batch(input,cached);
            if(!results[i])misses.push_back(i);else ++cache_hits;
        }
        // Exact shared snapshots need one execution and no result splitting.
        // Intrinsic evaluation remains per occurrence.
        std::vector<std::pair<size_t,size_t>> aliases;
        if(!slots.e.intrinsics&&misses.size()>1){
            std::unordered_map<const void*,size_t> seen;std::unordered_map<uint64_t,size_t> sequences;
            std::vector<size_t> distinct;
            for(auto i:misses){
                const auto& snap=pending[i].input;const auto& input=snap.get();
                auto found=seen.find(snap.identity());
                if(found!=seen.end()){aliases.emplace_back(i,found->second);continue;}
                // A cheap sampled fingerprint selects one representative.
                // Exact handle equality is always checked before aliasing.
                uint64_t fingerprint=input.size();
                if(!input.empty()){fingerprint=policy_hash(fingerprint,input.front());fingerprint=policy_hash(fingerprint,input[input.size()/2]);fingerprint=policy_hash(fingerprint,input.back());}
                auto candidate=sequences.find(fingerprint);
                if(candidate!=sequences.end()&&input==pending[candidate->second].input.get()){
                    aliases.emplace_back(i,candidate->second);seen.emplace(snap.identity(),candidate->second);
                }else{
                    distinct.push_back(i);seen.emplace(snap.identity(),i);sequences.try_emplace(fingerprint,i);
                }
            }
            misses.swap(distinct);
        }
        batches.executor.stats={};
        if(misses.size()==1){
            auto i=misses.front();size_t before=slots.e.a.live();
            auto packet=execute_team(pending[i].input,n);results[i]=std::get<Batches::Snapshot>(packet.value);
            if(slots.e.automatic()&&slots.e.a.live()==before)banks[i]->remember_batch(pending[i].input,*results[i],batches.executor.stats);
        }else if(!misses.empty()){
            // Interleave stripes so several pipelines occupy each read-only
            // wave. One dense deduplication table also shares identical roots
            // across pipelines, rather than repeating dispatch and JIT work.
            struct Stripe{size_t job,offset,begin,count;};
            std::vector<Stripe> stripes;std::vector<Id> combined;combined.reserve(total_items);
            std::vector<std::vector<Id>> split(count);
            size_t max_size=0;
            for(auto i:misses){auto size=pending[i].input.get().size();split[i].resize(size);max_size=std::max(max_size,size);}
            constexpr size_t STRIPE=256;
            for(size_t offset=0;offset<max_size;offset+=STRIPE)for(auto i:misses){
                const auto& input=pending[i].input.get();if(offset>=input.size())continue;
                size_t amount=std::min(STRIPE,input.size()-offset);
                stripes.push_back({i,offset,combined.size(),amount});
                combined.insert(combined.end(),input.begin()+offset,input.begin()+offset+amount);
            }
            auto packet=execute_team(Batches::Snapshot(std::move(combined)),n);
            const auto& values=std::get<Batches::Snapshot>(packet.value).get();
            // Independent disjoint destination slices can be copied in
            // parallel. Small copies stay serial to avoid wakeup cost.
            auto scatter=[&](size_t j){const auto& stripe=stripes[j];std::copy_n(values.begin()+stripe.begin,stripe.count,split[stripe.job].begin()+stripe.offset);};
            if(values.size()>=65536)frontier.pool().lanes.run(stripes.size(),scatter);
            else for(size_t j=0;j<stripes.size();++j)scatter(j);
            for(auto i:misses)results[i]=Batches::Snapshot(std::move(split[i]));
            // Multi-input waves do not install per-input memo entries:
            // deduplication and match statistics are wave-wide.
        }
        for(auto [alias,original]:aliases)results[alias]=results[original];
        std::vector<std::pair<std::string,Batches::Snapshot>> outputs;outputs.reserve(count);
        std::vector<ModifierPorter*> publishers;publishers.reserve(count);
        for(size_t i=0;i<count;++i){
            outputs.emplace_back(pending[i].dest,*results[i]);
            publishers.push_back(&porters_.pick(n,clock,porter_factory()));
        }
        batches.set_many(std::move(outputs));
        for(size_t i=0;i<count;++i){
            ++publishers[i]->transfers;publishers[i]->bytes+=results[i]->get().size()*sizeof(Id);
            queued_items-=pending.front().input.get().size();pending.pop_front();
        }
        automatic_jobs+=count;++pipeline_waves;pipeline_peak=std::max(pipeline_peak,count);
        return count;
    }
    void batch(const std::string& src,const std::string& dest){
        if(automatic&&slots.e.automatic()&&batches.get(src).size()>=256)pipeline(src,dest);
        else batches.apply(src,dest,frontier.pool().lanes);
    }
    void field_map(const std::string& src,const std::string& dest,const std::string& op,int64_t scalar){
        size_t n=data.as<DataBank::Field>(src).cells.size();
        if(automatic&&slots.e.automatic()&&n>=4096)workers_.pick(width(n,16384),clock,worker_factory()).field_map(data,src,dest,op,scalar);
        else data.map(src,dest,op,scalar,frontier.pool().lanes);
    }
    void field_zip(const std::string& x,const std::string& y,const std::string& dest,const std::string& op){
        size_t n=data.as<DataBank::Field>(x).cells.size();
        if(automatic&&slots.e.automatic()&&n>=4096)workers_.pick(width(n,16384),clock,worker_factory()).field_zip(data,x,y,dest,op);
        else data.zip(x,y,dest,op,frontier.pool().lanes);
    }
    void float_map(const std::string& src,const std::string& dest,const std::string& op,double scalar,const std::string& other={}){
        size_t n=data.as<FloatField>(src).cells.size();
        if(automatic&&slots.e.automatic()&&n>=4096)workers_.pick(width(n,16384),clock,worker_factory()).float_map(data,src,dest,op,scalar,other);
        else data.float_map(src,dest,op,scalar,frontier.pool().lanes,other);
    }
    void copy_data(const std::string& src,const std::string& dest){
        if(automatic&&slots.e.automatic())porter().copy_data(src,dest);
        else data.copy(src,dest);
    }
    void work(const std::string& kind,const std::string& src,const std::string& dest){
        auto packet=capture(kind,src);
        if(auto input=std::get_if<Batches::Snapshot>(&packet.value))porter().publish(dest,execute_team(*input,width(input->get().size(),16384)));
        else porter().publish(dest,worker().execute(packet));
    }
    void copy(const std::string& kind,const std::string& src,const std::string& dest){
        if(kind=="data")porter().copy_data(src,dest);
        else porter().publish(dest,capture(kind,src));
    }
    void route(const std::string& topic,ModifierRole role,const std::string& target,const std::string& next={}){
        if((role==ModifierRole::Worker||role==ModifierRole::Director)&&!next.empty())throw std::runtime_error("forwarding route has one event destination");
        director().route(topic,{role,target,next});
    }
    size_t pump(size_t budget){
        if(!directors_.entries[0].unit)return 0;
        auto& d=director();size_t done=0,pressure=d.queue.size(),n=width(pressure,32);
        while(done<budget&&!d.queue.empty()){
            auto& event=d.queue.front();auto route=d.routes.at(event.topic);
            bool forward=route.role==ModifierRole::Worker||route.role==ModifierRole::Director;
            std::string next=forward?route.target:route.next;
            if(!next.empty()&&!d.routes.count(next))throw std::runtime_error("unknown Director route "+next);
            auto& agent=directors_.pick(n,clock,director_factory());
            if(route.role==ModifierRole::Worker){
                if(auto batch=std::get_if<Batches::Snapshot>(&event.packet.value))event.packet=execute_team(*batch,n);
                else event.packet=workers_.pick(n,clock,worker_factory()).execute(event.packet);
            }
            else if(route.role==ModifierRole::Banker)store(route.target,event.packet,pressure);
            else if(route.role==ModifierRole::Porter)porters_.pick(n,clock,porter_factory()).publish(route.target,event.packet);
            ++agent.routed_jobs;++done;++d.delivered;
            if(next.empty()){d.bytes-=event.packet.bytes;d.queue.pop_front();}
            else{event.topic.swap(next);d.queue.splice(d.queue.end(),d.queue,d.queue.begin());}
        }
        return done;
    }
    std::vector<Id> roots()const{
        std::vector<Id> result;for(auto& entry:bankers_.entries)if(entry.unit)entry.unit->roots(result);
        if(directors_.entries[0].unit)directors_.entries[0].unit->roots(result);
        for(const auto& job:pending)result.insert(result.end(),job.input.get().begin(),job.input.get().end());
        return result;
    }
    std::string stats()const{
        std::string out=std::string("modifiers automatic=")+(automatic?"on":"off");
        auto report=[&](const char* name,const auto& pool,auto detail){
            if(!pool.created)return;
            out+="\n"+std::string(name)+" active="+std::to_string(pool.count())+" created="+std::to_string(pool.created)+" retired="+std::to_string(pool.retired)+" peak="+std::to_string(pool.peak);
            for(size_t i=0;i<pool.entries.size();++i)if(auto& unit=pool.entries[i].unit)out+="\n  "+std::string(name)+"#"+std::to_string(i)+" "+detail(*unit);
        };
        report("Worker",workers_,[](const auto& w){return "jobs="+std::to_string(w.jobs)+" items="+std::to_string(w.items)+" broadcasts="+std::to_string(w.broadcasts)+" shared_tiles="+std::to_string(w.shared_tiles)+" shared_items="+std::to_string(w.shared_items);});
        report("Banker",bankers_,[](const auto& b){return "keys="+std::to_string(b.stored.size())+" bytes="+std::to_string(b.bytes)+" writes="+std::to_string(b.writes)+" reads="+std::to_string(b.reads)+" hits="+std::to_string(b.hits)+" misses="+std::to_string(b.misses)+" batch_hits="+std::to_string(b.batch_hits)+" batch_misses="+std::to_string(b.batch_misses);});
        report("Porter",porters_,[](const auto& p){return "transfers="+std::to_string(p.transfers)+" logical_bytes="+std::to_string(p.bytes);});
        report("Director",directors_,[](const auto& d){return "pending="+std::to_string(d.queue.size())+" delivered="+std::to_string(d.delivered)+" emitted="+std::to_string(d.emitted)+" auto_jobs="+std::to_string(d.automatic_jobs)+" routed_jobs="+std::to_string(d.routed_jobs);});
        if(automatic_jobs)out+="\npipeline jobs="+std::to_string(automatic_jobs)+" cached="+std::to_string(cache_hits);
        if(team_runs||pipeline_waves||!pending.empty())out+="\nconcurrency team_runs="+std::to_string(team_runs)+" team_peak="+std::to_string(team_peak)+" waves="+std::to_string(pipeline_waves)+" pipeline_peak="+std::to_string(pipeline_peak)+" pending="+std::to_string(pending.size());
        return out;
    }
};
