#pragma once
// Frontier scheduling: a coroutine is a rooted continuation term, not a
// suspended C++ stack. One successful Resume -> Commit is its atomic turn.
enum class TaskState {Ready,Running,Waiting,Sleeping,Done,Cancelled,Faulted};
enum class WakeMode {Indexed,Scan};
inline const char* task_state_name(TaskState s){
    switch(s){case TaskState::Ready:return "ready";case TaskState::Running:return "running";
    case TaskState::Waiting:return "waiting";case TaskState::Sleeping:return "sleeping";
    case TaskState::Done:return "done";case TaskState::Cancelled:return "cancelled";
    case TaskState::Faulted:return "faulted";}return "unknown";
}
struct Frontier {
    using TaskId=size_t;
    static constexpr size_t MAX_TASKS=100000;
    struct Task {
        std::string name;Id continuation=NONE;std::vector<std::string> slots;
        TaskState state=TaskState::Ready;bool unmatched=false;uint64_t due=0,ticket=0;
        std::string error;bool threaded=false;
        int priority=0;uint64_t queued=0,deadline=UINT64_MAX;std::string group;TaskId join_target=SIZE_MAX;bool wide=false;
    };
    struct Timer {
        uint64_t due,ticket;TaskId id;
        bool operator<(const Timer& other)const{
            return due!=other.due?due>other.due:ticket>other.ticket;
        }
    };
    struct Stats {uint64_t attempts=0,commits=0,parks=0,wakes=0,watch_checks=0,faults=0,waves=0,parallel_turns=0,max_width=0,conflicts=0;};
    struct Pump {size_t turns;uint64_t tick;bool idle;};
    Slots& slots;Engine& e;Arena& a;WakeMode mode;
    Sym resume,commit,yield,wait,after,done,fork_tag,join_tag,joined_tag,failed_tag,resume_txn,commit_txn,txn_cons,txn_nil;
    std::vector<Task> tasks;
    std::unordered_map<std::string,TaskId> names;
    std::deque<TaskId> ready;
    std::set<TaskId> parked;
    std::map<TaskId,std::set<TaskId>> join_watchers;
    std::unordered_map<std::string,std::set<TaskId>> watchers;
    std::priority_queue<Timer> timers;
    uint64_t tick=0,ticket=0,fork_serial=0;Stats stats;
    bool priority_enabled=false,speculative=false;size_t speculative_retries=0;
    size_t worker_limit=2;std::unique_ptr<StrandPool> strand_pool,wide_pool;std::vector<StrandJob> wave_jobs;
    void workers(size_t n){if(n<1||n>8)throw std::runtime_error("workers must be 1..8");strand_pool.reset();wide_pool.reset();worker_limit=n;}
    explicit Frontier(Slots& systems,WakeMode m=WakeMode::Indexed):
        slots(systems),e(systems.e),a(e.a),mode(m),resume(a.symbol("Resume")),
        commit(a.symbol("Commit")),yield(a.symbol("Yield")),wait(a.symbol("Wait")),
        after(a.symbol("After")),done(a.symbol("Done")),fork_tag(a.symbol("Fork")),join_tag(a.symbol("Join")),joined_tag(a.symbol("Joined")),failed_tag(a.symbol("JoinFailed")),resume_txn(a.symbol("ResumeTxn")),commit_txn(a.symbol("CommitTxn")),txn_cons(a.symbol("TxnCons")),txn_nil(a.symbol("TxnNil")){
        if(slots.on_change)throw std::runtime_error("slot observer already attached");
        slots.on_change=[this](const std::vector<std::string>& changed){publish(changed);};
    }
    Frontier(const Frontier&)=delete;Frontier& operator=(const Frontier&)=delete;
    ~Frontier(){slots.on_change={};}
    TaskId lookup(const std::string& name)const{
        auto found=names.find(name);if(found==names.end())throw std::runtime_error("unknown task "+name);return found->second;
    }
    TaskId spawn(std::string name,Id continuation,std::vector<std::string> deps={},bool threaded=false,bool wide=false){
        if(tasks.size()>=MAX_TASKS)throw std::runtime_error("task budget exhausted");
        if(names.count(name))throw std::runtime_error("duplicate task "+name);
        if(!a.valid(continuation)||deps.size()>(wide?1024u:3u))throw std::runtime_error("invalid task continuation/dependencies");
        for(size_t i=0;i<deps.size();++i){slots.get(deps[i]);for(size_t j=0;j<i;++j)if(deps[j]==deps[i])throw std::runtime_error("duplicate task dependency");}
        TaskId id=tasks.size();tasks.push_back({std::move(name),continuation,std::move(deps),TaskState::Ready,false,0,0,{},threaded,0,tick,UINT64_MAX,{},SIZE_MAX,wide});
        names.emplace(tasks.back().name,id);ready.push_back(id);return id;
    }
    void park(TaskId id,bool unmatched){
        auto& t=tasks[id];t.state=TaskState::Waiting;t.unmatched=unmatched;
        parked.insert(id);if(mode==WakeMode::Indexed)for(const auto& name:t.slots)watchers[name].insert(id);
        ++stats.parks;
    }
    void unpark(TaskId id){
        auto& t=tasks[id];parked.erase(id);t.unmatched=false;
        if(mode==WakeMode::Indexed)for(const auto& name:t.slots){
            auto it=watchers.find(name);if(it!=watchers.end()){it->second.erase(id);if(it->second.empty())watchers.erase(it);}
        }
    }
    void enqueue(TaskId id){tasks[id].state=TaskState::Ready;tasks[id].queued=tick;ready.push_back(id);}
    // Publication happens after all slot values have been installed. The
    // watcher frontier is deduplicated and ordered by task creation ID.
    void publish(const std::vector<std::string>& changed){
        std::vector<TaskId> wake;
        if(mode==WakeMode::Indexed){
            for(const auto& name:changed){auto it=watchers.find(name);if(it==watchers.end())continue;
                for(auto id:it->second){wake.push_back(id);++stats.watch_checks;}
                // Every subscriber of this publication will leave the frontier.
                // Detach once rather than erase each ID separately.
                watchers.erase(it);
            }
            if(changed.size()>1){std::sort(wake.begin(),wake.end());wake.erase(std::unique(wake.begin(),wake.end()),wake.end());}
        }else{
            for(auto id:parked){++stats.watch_checks;const auto& deps=tasks[id].slots;
                bool affected=false;for(const auto& name:changed)if(std::find(deps.begin(),deps.end(),name)!=deps.end()){affected=true;break;}
                if(affected)wake.push_back(id);
            }
        }
        for(auto id:wake){unpark(id);enqueue(id);++stats.wakes;}
    }
    // New rules can make a previously unmatched continuation runnable even
    // without a slot publication. Explicit Wait tasks are not woken by this.
    void rule_added(){
        if(e.rules.empty())return;
        const auto& pattern=e.rules.back().before;
        if(pattern.var<0&&pattern.tag!=resume&&pattern.tag!=resume_txn)return;
        std::vector<TaskId> wake;
        for(auto id:parked)if(tasks[id].unmatched&&(pattern.var>=0||
            (tasks[id].wide?pattern.tag==resume_txn&&pattern.args.size()==2:pattern.tag==resume&&pattern.args.size()==tasks[id].slots.size()+1)))wake.push_back(id);
        for(auto id:wake){unpark(id);enqueue(id);++stats.wakes;}
    }
    void resolve_join(TaskId id){
        auto& t=tasks[id];if(t.join_target==SIZE_MAX)return;
        auto& target=tasks[t.join_target];if(!terminal(target.state))return;
        Id next=target.state==TaskState::Done?a.make(joined_tag,{target.continuation,t.continuation}):a.make(failed_tag,{t.continuation});
        t.join_target=SIZE_MAX;t.continuation=next;enqueue(id);++stats.wakes;
    }
    void notify_terminal(TaskId id){
        auto it=join_watchers.find(id);if(it==join_watchers.end())return;
        auto waiting=std::move(it->second);join_watchers.erase(it);
        for(auto i:waiting)if(tasks[i].state==TaskState::Waiting&&tasks[i].join_target==id){
            try{resolve_join(i);}catch(const std::exception& error){tasks[i].join_target=SIZE_MAX;fault(i,error);}
        }
    }
    bool wake(TaskId id){
        auto& t=tasks.at(id);
        if(t.state==TaskState::Waiting){if(t.join_target!=SIZE_MAX)return false;unpark(id);enqueue(id);++stats.wakes;return true;}
        if(t.state==TaskState::Sleeping){enqueue(id);++stats.wakes;return true;}
        return false;
    }
    bool cancel(TaskId id){
        auto& t=tasks.at(id);
        if(t.state!=TaskState::Ready&&t.state!=TaskState::Waiting&&t.state!=TaskState::Sleeping)return false;
        if(t.state==TaskState::Waiting)unpark(id);
        if(t.join_target!=SIZE_MAX){auto it=join_watchers.find(t.join_target);if(it!=join_watchers.end()){it->second.erase(id);if(it->second.empty())join_watchers.erase(it);}}
        t.state=TaskState::Cancelled;t.continuation=NONE;t.join_target=SIZE_MAX;notify_terminal(id);return true;
    }
    bool terminal(TaskState state)const{return state==TaskState::Done||state==TaskState::Cancelled||state==TaskState::Faulted;}
    // Terminal metadata can be discarded, but task IDs are not recycled; no
    // stale ready entry or timer can ever refer to a new task.
    void forget(TaskId id){
        auto& t=tasks.at(id);if(!terminal(t.state))throw std::runtime_error("task must be terminal before forget");
        names.erase(t.name);t.name.clear();t.continuation=NONE;t.slots.clear();t.error.clear();
    }
    void clean_timers(){
        while(!timers.empty()){
            auto top=timers.top();const auto& t=tasks[top.id];
            if(t.state==TaskState::Sleeping&&t.ticket==top.ticket)break;
            timers.pop();
        }
    }
    void release_timers(){
        clean_timers();
        while(!timers.empty()&&timers.top().due<=tick){
            auto item=timers.top();timers.pop();enqueue(item.id);++stats.wakes;clean_timers();
        }
    }
    void clean_ready(){while(!ready.empty()&&tasks[ready.front()].state!=TaskState::Ready)ready.pop_front();}
    uint64_t delay(Id id)const{
        const Node& n=a.nodes.at(id);if(n.arity)throw std::runtime_error("After delay must be an integer atom");
        auto value=a.labels[n.tag];if(value.rfind("I64.",0)==0)value=value.substr(4);uint64_t result=0;
        if(value.empty())throw std::runtime_error("invalid delay");
        for(char c:value){if(c<'0'||c>'9')throw std::runtime_error("After delay must be an integer atom");
            result=result*10+static_cast<unsigned>(c-'0');if(result>1000000000ull)throw std::runtime_error("After delay exceeds limit");}
        return result;
    }
    void fault(TaskId id,const std::exception& error){
            // Invalid rules or directives fault only their task. The normal
            // validation path rejects before changing any declared slot.
            // A resource failure after publication is outside logical rollback;
            // do not leave a faulted task registered in the wait index.
            if(tasks[id].state==TaskState::Waiting)unpark(id);
            tasks[id].state=TaskState::Faulted;tasks[id].join_target=SIZE_MAX;tasks[id].error=error.what();++stats.faults;notify_terminal(id);
    }
    void finish_turn(TaskId id,const std::optional<std::array<Id,4>>& output){
        if(!output){park(id,true);return;}
        finish_commit(id,(*output)[0],output->data()+1);
    }
    void finish_commit(TaskId id,Id directive,const Id* values){
        auto& t=tasks[id];
            Node control=a.nodes[directive];
            if(e.intrinsics&&control.arity==3&&a.labels[control.tag]=="Gate"){
                // Resolve just the decision, preserving the selected directive's raw payload.
                size_t budget=1000;
                while(control.arity==3&&a.labels[control.tag]=="Gate"){
                    if(!budget--)throw std::runtime_error("task Gate budget exhausted");
                    auto next=e.step(directive);if(!next)throw std::runtime_error("task Gate did not resolve");directive=*next;control=a.nodes[directive];
                }
            }
            // Validate the complete continuation directive BEFORE any publication.
            TaskState next;Id next_term=NONE,child=NONE;uint64_t due=0;
            std::string child_name;std::vector<std::string> child_slots;TaskId join=SIZE_MAX;
            if(control.tag==yield&&control.arity==1){next=TaskState::Ready;next_term=control.args[0];}
            else if(control.tag==wait&&control.arity==1){next=TaskState::Waiting;next_term=control.args[0];}
            else if(control.tag==after&&control.arity==2){
                uint64_t d=delay(control.args[0]);if(d>std::numeric_limits<uint64_t>::max()-tick)throw std::runtime_error("logical clock overflow");
                due=tick+d;next=d?TaskState::Sleeping:TaskState::Ready;next_term=control.args[1];
            }else if(control.tag==done&&control.arity==1){next=TaskState::Done;next_term=control.args[0];}
            else if(control.tag==fork_tag&&control.arity==2){
                if(tasks.size()>=MAX_TASKS)throw std::runtime_error("task budget exhausted");
                next=TaskState::Ready;next_term=control.args[0];child=control.args[1];child_slots=t.slots;
                do{child_name=t.name+"."+std::to_string(++fork_serial);}while(names.count(child_name));
            }else if(control.tag==join_tag&&control.arity==2){
                const auto& target=a.nodes[control.args[0]];if(target.arity)throw std::runtime_error("Join target must be a task name");
                join=lookup(a.labels[target.tag]);
                for(auto dependency=join;dependency!=SIZE_MAX;dependency=tasks[dependency].join_target)
                    if(dependency==id)throw std::runtime_error("join cycle");
                next=TaskState::Waiting;next_term=control.args[1];
                if(terminal(tasks[join].state)){
                    next_term=tasks[join].state==TaskState::Done?a.make(joined_tag,{tasks[join].continuation,next_term}):a.make(failed_tag,{next_term});
                    join=SIZE_MAX;next=TaskState::Ready;
                }
            }else throw std::runtime_error("Commit requires Yield, Wait, After, Done, Fork or Join continuation");
            // A task does not observe its own changes: it is Running until
            // the transaction publishes, then enters its new frontier state.
            slots.commit(t.slots,values);++stats.commits;
            t.continuation=next_term;t.state=next;
            if(next==TaskState::Ready)enqueue(id);
            else if(next==TaskState::Waiting){if(join!=SIZE_MAX){t.join_target=join;join_watchers[join].insert(id);}else park(id,false);}
            else if(next==TaskState::Sleeping){t.due=due;t.ticket=++ticket;timers.push({due,t.ticket,id});}
            if(next==TaskState::Done)notify_terminal(id);
            if(child!=NONE){
                auto priority=t.priority;auto deadline=t.deadline;auto group=t.group;bool threaded=t.threaded,wide=t.wide;
                auto child_id=spawn(std::move(child_name),child,std::move(child_slots),threaded,wide);
                tasks[child_id].priority=priority;tasks[child_id].deadline=deadline;tasks[child_id].group=std::move(group);
            }
    }
    StrandJob input_for(TaskId id)const{
        const auto& t=tasks[id];StrandJob job;job.count=t.slots.size()+1;
        job.input[0]=t.continuation;
        for(size_t i=0;i<t.slots.size();++i)job.input[i+1]=slots.get(t.slots[i]);
        return job;
    }
    Id wide_input(const Task& t){
        Id tail=a.make(txn_nil);
        for(auto it=t.slots.rbegin();it!=t.slots.rend();++it)tail=a.make(txn_cons,{slots.get(*it),tail});
        return tail;
    }
    void finish_wide(TaskId id,Id directive,Id tail){
        auto& t=tasks[id];std::vector<Id> values;values.reserve(t.slots.size());
        for(size_t j=0;j<t.slots.size();++j){Node n=a.nodes[tail];if(n.tag!=txn_cons||n.arity!=2)throw std::runtime_error("transaction result length");values.push_back(n.args[0]);tail=n.args[1];}
        Node end=a.nodes[tail];if(end.tag!=txn_nil||end.arity!=0)throw std::runtime_error("transaction result length");
        finish_commit(id,directive,values.data());
    }
    void turn(TaskId id){
        tasks[id].state=TaskState::Running;++stats.attempts;
        try{
            if(tasks[id].wide){
                auto& t=tasks[id];auto tail=wide_input(t);
                auto next=e.rewrite(a.make(resume_txn,{t.continuation,tail}));
                if(!next){park(id,true);return;}
                Node result=a.nodes[*next];
                if(result.tag!=commit_txn||result.arity!=2)throw std::runtime_error("expected CommitTxn(directive,list)");
                finish_wide(id,result.args[0],result.args[1]);
            }else{auto job=input_for(id);finish_turn(id,e.project(resume,job.input.data(),job.count,commit,job.count));}
        }catch(const std::exception& error){fault(id,error);}
    }
    StrandPool& pool(){if(!strand_pool)strand_pool=std::make_unique<StrandPool>(e,resume,commit,worker_limit);return *strand_pool;}
    size_t wave(size_t budget){
        if(worker_limit<2||budget<2||!e.wildcards.empty()||e.backend==Backend::Interpreted)return 0;
        bool wide=tasks[ready.front()].wide;
        Sym input_tag=wide?resume_txn:resume,output_tag=wide?commit_txn:commit;
        std::array<int,5> eligibility{}; // 0 unknown, 1 eligible, -1 serial
        auto eligible=[&](TaskId id){
            const auto& t=tasks[id];
            if(t.state!=TaskState::Ready||!t.threaded||t.wide!=wide)return false;
            auto count=wide?2:t.slots.size()+1;auto& safe=eligibility[count];
            if(!safe){
                safe=1;if(auto bucket=e.lookup(input_tag,count))
                    for(auto i:*bucket)if(!e.code[i].projectable(output_tag,count)){safe=-1;break;}
            }
            return safe==1;
        };
        if(!eligible(ready.front()))return 0;
        std::vector<TaskId> ids;ids.reserve(std::min(worker_limit*16,budget));
        std::set<std::string> used;
        for(auto id:ready){
            if(ids.size()>=worker_limit*16||ids.size()>=budget||!eligible(id))break;
            const auto& deps=tasks[id].slots;
            bool conflict=false;for(const auto& name:deps)if(used.count(name)){conflict=true;break;}
            if(conflict){++stats.conflicts;if(!speculative)break;}
            used.insert(deps.begin(),deps.end());ids.push_back(id);
        }
        if(ids.size()<2)return 0;
        if(ids.size()>std::numeric_limits<uint64_t>::max()-tick)throw std::runtime_error("logical clock exhausted");
        std::optional<AdaptivePolicy::Decision> decision;
        size_t active=worker_limit;bool use_native=true;
        if(e.automatic()){
            unsigned arities=0;for(auto id:ids)arities|=1u<<(wide?2:tasks[id].slots.size()+1);
            uint64_t key=policy_hash(policy_hash(arities,size_class(ids.size())),worker_limit);
            key=policy_hash(key,Engine::key(a.nodes[tasks[ids.front()].continuation].tag,a.nodes[tasks[ids.front()].continuation].arity));
            auto& profile=e.policy().profile(Family::Strand,key);
            if(!profile.calls)for(size_t count=1;count<=4;++count)if(arities&(1u<<count))profile.work=std::max(profile.work,e.estimate(input_tag,count));
            size_t cost=profile.work;uint32_t options=strategy_bit(Strategy::Serial);
            bool enough=ids.size()>=8||cost>=64;
            if(enough){
                options|=parallel_options(false,worker_limit);
                if(e.native_enabled&&cost>=8)options|=parallel_options(true,worker_limit);
            }
            auto preferred=Strategy::Serial;
            if(enough&&ids.size()*cost>=512){
                size_t width=ids.size()*cost>=4096?worker_limit:std::min<size_t>(worker_limit,2);
                preferred=lane_strategy(e.native_enabled&&cost>=8,width);
            }
            decision=e.policy().choose(Family::Strand,key,options,preferred);
            if(decision->mode==Strategy::Serial){
                size_t completed=0;
                if(!priority_enabled)for(size_t i=0;i<ids.size();++i)ready.pop_front();
                for(auto id:ids){
                    if(priority_enabled){order_ready();if(ready.empty()||ready.front()!=id)break;ready.pop_front();}
                    ++tick;turn(id);release_timers();++completed;
                }
                e.policy().observe(*decision,completed);return completed;
            }
            active=strategy_lanes(decision->mode);use_native=strategy_native(decision->mode);
        }
        std::vector<std::vector<uint64_t>> stamps(ids.size());
        if(speculative)for(size_t i=0;i<ids.size();++i)for(auto& slot:tasks[ids[i]].slots)stamps[i].push_back(slots.version(slot));
        wave_jobs.resize(ids.size());
        auto& jobs=wave_jobs;
        for(size_t i=0;i<ids.size();++i){
            auto& job=jobs[i];const auto& t=tasks[ids[i]];
            job.count=wide?2:t.slots.size()+1;job.input[0]=t.continuation;
            if(wide)job.input[1]=wide_input(t);
            else for(size_t j=0;j<t.slots.size();++j)job.input[j+1]=slots.get(t.slots[j]);
            job.native_calls=0;job.proposal.matched=false;job.proposal.error=nullptr;
            job.proposal.output.fill(0);job.proposal.staged.clear();
        }
        if(wide){if(!wide_pool)wide_pool=std::make_unique<StrandPool>(e,resume_txn,commit_txn,worker_limit);wide_pool->run(jobs,use_native,active);}
        else pool().run(jobs,use_native,active);
        if(!priority_enabled)for(size_t i=0;i<ids.size();++i)ready.pop_front();
        size_t completed=0;
        ++stats.waves;stats.max_width=std::max<uint64_t>(stats.max_width,ids.size());
        for(size_t i=0;i<ids.size();++i){
            auto id=ids[i];
            if(priority_enabled){order_ready();if(ready.empty()||ready.front()!=id)break;ready.pop_front();}
            ++tick;++completed;++stats.parallel_turns;
            bool stale=false;
            if(speculative)for(size_t j=0;j<stamps[i].size();++j)if(slots.version(tasks[id].slots[j])!=stamps[i][j])stale=true;
            if(stale){++speculative_retries;turn(id);release_timers();continue;}
            tasks[id].state=TaskState::Running;++stats.attempts;
            try{
                auto output=jobs[i].proposal.publish(a);
                if(wide){if(output)finish_wide(id,(*output)[0],(*output)[1]);else park(id,true);}
                else finish_turn(id,output);
            }
            catch(const std::exception& error){fault(id,error);}
            release_timers();
        }
        if(decision)e.policy().observe(*decision,completed);
        return completed;
    }
    void order_ready(){
        if(!priority_enabled)return;
        std::stable_sort(ready.begin(),ready.end(),[&](TaskId x,TaskId y){
            auto score=[&](TaskId id){auto& t=tasks[id];
                // Bounded explicit priorities, unbounded logical aging.
                uint64_t age=(tick-t.queued)/8;
                return static_cast<int64_t>(std::min<uint64_t>(age,INT64_MAX-1000))+t.priority+(t.deadline<=tick?100:0);
            };
            return score(x)>score(y);
        });
        clean_ready();
    }
    void configure(TaskId id,int priority,uint64_t deadline=UINT64_MAX){
        if(priority<-100||priority>100)throw std::runtime_error("priority must be -100..100");
        tasks.at(id).priority=priority;tasks[id].deadline=deadline;priority_enabled=true;
    }
    void join_group(TaskId id,const std::string& name){tasks.at(id).group=name;}
    size_t cancel_group(const std::string& name){size_t n=0;for(size_t i=0;i<tasks.size();++i)if(tasks[i].group==name&&cancel(i))++n;return n;}
    bool group_done(const std::string& name)const{
        bool any=false;for(auto& t:tasks)if(t.group==name){any=true;if(!terminal(t.state))return false;}return any;
    }
    size_t priority_budget(size_t budget)const{return budget;}
    Pump pump(size_t budget){
        size_t turns=0;
        while(turns<budget){
            release_timers();clean_ready();clean_timers();
            if(ready.empty()){
                if(timers.empty())break;
                tick=std::max(tick,timers.top().due);release_timers();clean_ready();
                if(ready.empty())break;
            }
            order_ready();
            if(auto count=wave(priority_budget(budget-turns))){turns+=count;continue;}
            auto id=ready.front();ready.pop_front();
            if(tick==std::numeric_limits<uint64_t>::max())throw std::runtime_error("logical clock exhausted");
            ++tick;++turns;turn(id);
        }
        release_timers();clean_ready();clean_timers();
        return {turns,tick,ready.empty()&&timers.empty()};
    }
    size_t collect(std::vector<Id> roots={},bool minor=false){
        roots.reserve(roots.size()+tasks.size());
        for(const auto& t:tasks)if(t.continuation!=NONE)roots.push_back(t.continuation);
        return slots.collect(std::move(roots),minor);
    }
    std::string summary()const{
        std::array<size_t,7> count{};for(const auto& t:tasks)if(!t.name.empty())++count[static_cast<size_t>(t.state)];
        return "frontier tick="+std::to_string(tick)+" ready="+std::to_string(count[0])+
            " waiting="+std::to_string(count[2])+" sleeping="+std::to_string(count[3])+
            " done="+std::to_string(count[4])+" cancelled="+std::to_string(count[5])+
            " faulted="+std::to_string(count[6])+" attempts="+std::to_string(stats.attempts)+
            " commits="+std::to_string(stats.commits)+" wakes="+std::to_string(stats.wakes)+
            " watcher_visits="+std::to_string(stats.watch_checks)+" waves="+std::to_string(stats.waves)+
            " parallel_turns="+std::to_string(stats.parallel_turns)+" max_width="+std::to_string(stats.max_width)+
            " conflicts="+std::to_string(stats.conflicts)+" strand_native_calls="+std::to_string(strand_pool?strand_pool->native_calls:0)+
            " compiled_chunks="+std::to_string(strand_pool?strand_pool->compiled_chunks:0);
    }
    std::string describe(TaskId id)const{
        const auto& t=tasks.at(id);std::string result=t.name+" "+task_state_name(t.state);
        if(t.continuation!=NONE)result+=" "+a.show(t.continuation);
        if(t.state==TaskState::Sleeping)result+=" due="+std::to_string(t.due);
        if(t.state==TaskState::Faulted)result+=" error="+t.error;
        return result;
    }
};
