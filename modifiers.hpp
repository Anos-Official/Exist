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
    size_t jobs=0,items=0,broadcasts=0;
    ModifierWorker(Batches& b,Frontier& f):batches(b),frontier(f){}
    ModifierPacket execute(const ModifierPacket& packet){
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
            auto result=batches.executor.apply(input,frontier.pool().lanes);
            ++jobs;items+=input.size();return ModifierPacket(Batches::Snapshot(std::move(result)));
        }
        if(auto id=std::get_if<Id>(&packet.value)){
            auto result=batches.executor.apply({*id},frontier.pool().lanes);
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
    size_t bytes=0,delivered=0,emitted=0;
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
// The adaptive controller lazily provisions each role, reusing the Frontier
// lane pool rather than creating competing worker threads.
class Modifiers {
    Slots& slots;Frontier& frontier;Batches& batches;DataBank& data;
    std::unique_ptr<ModifierWorker> worker_;
    std::unique_ptr<ModifierBanker> banker_;
    std::unique_ptr<ModifierPorter> porter_;
    std::unique_ptr<ModifierDirector> director_;
public:
    bool automatic;
    Modifiers(Slots& s,Frontier& f,Batches& b,DataBank& d):slots(s),frontier(f),batches(b),data(d),automatic(s.e.automatic()){}
    ModifierWorker& worker(){if(!worker_)worker_=std::make_unique<ModifierWorker>(batches,frontier);return *worker_;}
    ModifierBanker& banker(){if(!banker_)banker_=std::make_unique<ModifierBanker>(slots.e);return *banker_;}
    ModifierPorter& porter(){if(!porter_)porter_=std::make_unique<ModifierPorter>(slots,batches,data);return *porter_;}
    ModifierDirector& director(){if(!director_)director_=std::make_unique<ModifierDirector>();return *director_;}
    ModifierPacket capture(const std::string& kind,const std::string& name)const{
        if(kind=="slot")return ModifierPacket(slots.get(name));
        if(kind=="batch")return ModifierPacket(batches.snapshot(name));
        if(kind=="data")return ModifierPacket(data.get(name));
        throw std::runtime_error("expected slot, batch or data");
    }
    void batch(const std::string& src,const std::string& dest){
        if(automatic&&slots.e.automatic()&&batches.get(src).size()>=256){
            auto packet=worker().execute(capture("batch",src));
            // Ordinary batch publication retains its previous statistics.
            batches.set_snapshot(dest,std::get<Batches::Snapshot>(packet.value));
        }else batches.apply(src,dest,frontier.pool().lanes);
    }
    // Numeric Fields already have checked, tiled SIMD/native kernels.
    // The controller provisions a Worker for large fields without allocating
    // a second pool or moving numeric storage through the symbolic arena.
    void field_map(const std::string& src,const std::string& dest,const std::string& op,int64_t scalar){
        size_t n=data.as<DataBank::Field>(src).cells.size();
        if(automatic&&slots.e.automatic()&&n>=4096)worker().field_map(data,src,dest,op,scalar);
        else data.map(src,dest,op,scalar,frontier.pool().lanes);
    }
    void field_zip(const std::string& x,const std::string& y,const std::string& dest,const std::string& op){
        size_t n=data.as<DataBank::Field>(x).cells.size();
        if(automatic&&slots.e.automatic()&&n>=4096)worker().field_zip(data,x,y,dest,op);
        else data.zip(x,y,dest,op,frontier.pool().lanes);
    }
    void float_map(const std::string& src,const std::string& dest,const std::string& op,double scalar,const std::string& other={}){
        size_t n=data.as<FloatField>(src).cells.size();
        if(automatic&&slots.e.automatic()&&n>=4096)worker().float_map(data,src,dest,op,scalar,other);
        else data.float_map(src,dest,op,scalar,frontier.pool().lanes,other);
    }
    void copy_data(const std::string& src,const std::string& dest){
        if(automatic&&slots.e.automatic())porter().copy_data(src,dest);
        else data.copy(src,dest);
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
        if(!director_)return 0;
        auto& d=*director_;size_t done=0;
        while(done<budget&&!d.queue.empty()){
            auto& event=d.queue.front();auto route=d.routes.at(event.topic);
            bool forward=route.role==ModifierRole::Worker||route.role==ModifierRole::Director;
            std::string next=forward?route.target:route.next;
            if(!next.empty()&&!d.routes.count(next))throw std::runtime_error("unknown Director route "+next);
            // Worker output has the same packet cardinality. Agent-local work
            // is completed before publication; any fault leaves the event queued.
            if(route.role==ModifierRole::Worker)event.packet=worker().execute(event.packet);
            else if(route.role==ModifierRole::Banker)banker().store(route.target,event.packet);
            else if(route.role==ModifierRole::Porter)porter().publish(route.target,event.packet);
            ++done;++d.delivered;
            if(next.empty()){d.bytes-=event.packet.bytes;d.queue.pop_front();}
            else{event.topic.swap(next);d.queue.splice(d.queue.end(),d.queue,d.queue.begin());}
        }
        return done;
    }
    std::vector<Id> roots()const{
        std::vector<Id> result;if(banker_)banker_->roots(result);if(director_)director_->roots(result);return result;
    }
    std::string stats()const{
        std::string out=std::string("modifiers automatic=")+(automatic?"on":"off");
        if(worker_)out+="\nWorker jobs="+std::to_string(worker_->jobs)+" items="+std::to_string(worker_->items)+" broadcasts="+std::to_string(worker_->broadcasts);
        if(banker_)out+="\nBanker keys="+std::to_string(banker_->stored.size())+" bytes="+std::to_string(banker_->bytes)+" writes="+std::to_string(banker_->writes)+" reads="+std::to_string(banker_->reads)+" hits="+std::to_string(banker_->hits)+" misses="+std::to_string(banker_->misses);
        if(porter_)out+="\nPorter transfers="+std::to_string(porter_->transfers)+" logical_bytes="+std::to_string(porter_->bytes);
        if(director_)out+="\nDirector pending="+std::to_string(director_->queue.size())+" delivered="+std::to_string(director_->delivered)+" emitted="+std::to_string(director_->emitted);
        return out;
    }
};
