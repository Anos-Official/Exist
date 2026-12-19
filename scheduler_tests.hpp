#pragma once
void scheduler_tests(){
    // A no-match is a suspended transaction; no explicit wait instruction.
    Arena a;Engine e(a);Slots slots{e,{}};Frontier f(slots);
    Id empty=a.atom("Empty"),nil=a.atom("Nil"),msg=a.atom("Hello");
    slots.set("network",empty);slots.set("inbox",nil);slots.set("unrelated",empty);
    e.add(p(a,"Resume",{p(a,"Receive"),p(a,"Packet",{v(0)}),v(1)}),
          p(a,"Commit",{p(a,"Done",{v(0)}),p(a,"Empty"),p(a,"Cons",{v(0),v(1)})}));
    auto receiver=f.spawn("receiver",a.atom("Receive"),{"network","inbox"});
    auto first=f.pump(10);auto attempts=f.stats.attempts;
    check(first.turns==1&&first.idle&&f.tasks[receiver].state==TaskState::Waiting&&f.pump(100).turns==0&&f.stats.attempts==attempts,"frontier parks unmatched continuations without polling");
    slots.set("unrelated",msg);
    check(f.pump(10).turns==0&&f.stats.wakes==0,"unrelated slot publication does not wake coroutine");
    slots.set("network",a.term("Packet",{msg}));
    f.pump(10);
    check(f.tasks[receiver].state==TaskState::Done&&f.tasks[receiver].continuation==msg&&slots.get("network")==empty&&a.show(slots.get("inbox"))=="Cons(Hello, Nil)","slot publication resumes conditional atomic transaction");
    // Two changed slots produce one wake per task; task sees the complete commit.
    e.add(p(a,"Resume",{p(a,"Observe"),p(a,"A"),p(a,"B")}),p(a,"Commit",{p(a,"Done",{p(a,"Seen")}),p(a,"A"),p(a,"B")}));
    auto observer=f.spawn("observer",a.atom("Observe"),{"network","inbox"});f.pump(10);
    auto wakes=f.stats.wakes;Id both[]={a.atom("A"),a.atom("B")};slots.commit({"network","inbox"},both);
    check(f.stats.wakes==wakes+1&&f.pump(10).turns==1&&a.show(f.tasks[observer].continuation)=="Seen","multi-slot publication deduplicates wakes and exposes full commit");
    // Explicit Wait does not see the task's own publication. Structural
    // equality rather than allocation identity governs a wake.
    e.add(p(a,"Resume",{p(a,"Writer"),v(0)}),p(a,"Commit",{p(a,"Wait",{p(a,"Again")}),p(a,"Box",{p(a,"Val")})}));
    e.add(p(a,"Resume",{p(a,"Again"),v(0)}),p(a,"Commit",{p(a,"Done",{p(a,"Woke")}),v(0)}));
    auto writer=f.spawn("writer",a.atom("Writer"),{"network"});f.pump(10);
    check(f.tasks[writer].state==TaskState::Waiting&&f.pump(10).turns==0,"explicit wait ignores its own atomic publication");
    slots.set("network",a.term("Box",{a.atom("Val")}));
    check(f.pump(10).turns==0,"identical structural publication does not wake waiters");
    slots.set("network",empty);f.pump(10);check(f.tasks[writer].state==TaskState::Done,"explicit wait resumes on later change");
    // New rules wake unmatched waits only.
    auto unknown=f.spawn("unknown",a.atom("Unknown"));
    e.add(p(a,"Resume",{p(a,"Hold")}),p(a,"Commit",{p(a,"Wait",{p(a,"Later")})}));
    auto hold=f.spawn("hold",a.atom("Hold"));f.pump(10);
    e.add(p(a,"UnrelatedRule"),p(a,"UnrelatedResult"));f.rule_added();
    check(f.tasks[unknown].state==TaskState::Waiting&&f.pump(10).turns==0,"unrelated rule registration leaves unmatched task parked");
    e.add(p(a,"Resume",{p(a,"Unknown")}),p(a,"Commit",{p(a,"Done",{p(a,"Found")})}));f.rule_added();f.pump(10);
    check(f.tasks[unknown].state==TaskState::Done&&f.tasks[hold].state==TaskState::Waiting,"rule epoch wakes unmatched but not explicit wait tasks");
    check(f.wake(hold)&&f.pump(1).turns==1&&f.tasks[hold].state==TaskState::Waiting,"manual wake retries a parked continuation");
    // Timers advance a logical clock only; no wall-time sleeping.
    e.add(p(a,"Resume",{p(a,"TimerStart")}),p(a,"Commit",{p(a,"After",{p(a,"5"),p(a,"TimerEnd")})}));
    e.add(p(a,"Resume",{p(a,"TimerEnd")}),p(a,"Commit",{p(a,"Done",{p(a,"Finished")})}));
    auto timer=f.spawn("timer",a.atom("TimerStart"));auto t0=f.tick;f.pump(1);
    check(f.tasks[timer].state==TaskState::Sleeping&&f.tasks[timer].due==t0+6,"logical timer suspends continuation at specified tick");
    f.pump(1);check(f.tasks[timer].state==TaskState::Done&&f.tick==t0+7,"idle scheduler jumps to next timer without polling");
    auto cancelled=f.spawn("cancelled",a.atom("TimerStart"));f.pump(1);check(f.cancel(cancelled)&&f.pump(10).turns==0&&f.tasks[cancelled].continuation==NONE,"cancel removes sleeping task and ignores stale timer");
    f.forget(cancelled);check(f.spawn("cancelled",a.atom("TimerEnd"))!=cancelled,"forgotten names reusable without reusing queued task IDs");f.pump(1);
    // Equal deadlines are released in registration order.
    e.add(p(a,"Resume",{p(a,"Delay",{v(0),v(1)}),v(2)}),p(a,"Commit",{p(a,"After",{v(0),p(a,"Mark",{v(1)})}),v(2)}));
    e.add(p(a,"Resume",{p(a,"Mark",{v(0)}),v(1)}),p(a,"Commit",{p(a,"Done",{v(0)}),p(a,"Cons",{v(0),v(1)})}));
    slots.set("timerlog",nil);auto timer_a=f.spawn("timerA",a.term("Delay",{a.atom("2"),a.atom("A")}),{"timerlog"});
    auto timer_b=f.spawn("timerB",a.term("Delay",{a.atom("1"),a.atom("B")}),{"timerlog"});
    f.pump(2);check(f.tasks[timer_a].due==f.tasks[timer_b].due,"equal logical timer deadlines");
    f.pump(2);check(a.show(slots.get("timerlog"))=="Cons(B, Cons(A, Nil))","equal timers resume in FIFO registration order");
    auto zero=f.spawn("zero",a.term("Delay",{a.atom("0"),a.atom("Z")}),{"timerlog"});
    f.pump(1);check(f.tasks[zero].state==TaskState::Ready,"zero delay yields without sleeping");f.pump(1);
    // Fairness: two coroutines append to the same log in turn order.
    e.add(p(a,"Resume",{p(a,"Round",{v(0),p(a,"First")}),v(1)}),p(a,"Commit",{p(a,"Yield",{p(a,"Round",{v(0),p(a,"Last")})}),p(a,"Cons",{v(0),v(1)})}));
    e.add(p(a,"Resume",{p(a,"Round",{v(0),p(a,"Last")}),v(1)}),p(a,"Commit",{p(a,"Done",{v(0)}),p(a,"Cons",{v(0),v(1)})}));
    slots.set("log",nil);
    auto ta=f.spawn("a",a.term("Round",{a.atom("A"),a.atom("First")}),{"log"});
    auto tb=f.spawn("b",a.term("Round",{a.atom("B"),a.atom("First")}),{"log"});
    f.pump(2);check(a.show(slots.get("log"))=="Cons(B, Cons(A, Nil))"&&f.tasks[ta].state==TaskState::Ready&&f.tasks[tb].state==TaskState::Ready,"FIFO yield gives each ready coroutine one atomic turn");
    f.pump(2);check(a.show(slots.get("log"))=="Cons(B, Cons(A, Cons(B, Cons(A, Nil))))"&&f.tasks[ta].state==TaskState::Done&&f.tasks[tb].state==TaskState::Done,"round-robin coroutine order deterministic");
    // Fault before publication; subsequent tasks still execute.
    e.add(p(a,"Resume",{p(a,"BadDirective"),v(0)}),p(a,"Commit",{p(a,"Invalid"),p(a,"Changed")}));
    Id before=slots.get("log");auto bad=f.spawn("bad",a.atom("BadDirective"),{"log"});auto good=f.spawn("good",a.atom("TimerEnd"));
    f.pump(2);check(f.tasks[bad].state==TaskState::Faulted&&slots.get("log")==before&&f.tasks[good].state==TaskState::Done,"invalid directive faults one task without publishing slot changes");
    // Fork uses ordinary terms, not OS threads.
    e.add(p(a,"Resume",{p(a,"Parent")}),p(a,"Commit",{p(a,"Fork",{p(a,"ParentEnd"),p(a,"Child")})}));
    e.add(p(a,"Resume",{p(a,"ParentEnd")}),p(a,"Commit",{p(a,"Done",{p(a,"ParentResult")})}));
    e.add(p(a,"Resume",{p(a,"Child")}),p(a,"Commit",{p(a,"Done",{p(a,"ChildResult")})}));
    auto parent=f.spawn("parent",a.atom("Parent"));f.pump(3);
    check(f.tasks[parent].state==TaskState::Done&&a.show(f.tasks[f.lookup("parent.1")].continuation)=="ChildResult","fork produces independently scheduled continuation");
    // Suspended and completed task terms are GC roots.
    slots.set("gate",empty);
    e.add(p(a,"Resume",{p(a,"Keep",{v(0)}),p(a,"Signal")}),p(a,"Commit",{p(a,"Done",{v(0)}),p(a,"Signal")}));
    auto keeper=f.spawn("keeper",a.term("Keep",{a.term("Payload",{msg})}),{"gate"});f.pump(1);
    f.collect();check(a.show(f.tasks[keeper].continuation)=="Keep(Payload(Hello))","GC retains suspended compound continuation");
    slots.set("gate",a.atom("Signal"));f.pump(1);f.collect();check(a.show(f.tasks[keeper].continuation)=="Payload(Hello)","GC retains completed coroutine result");
    // Hot scheduled transforms use the same controller native backend.
    Arena hot;Engine he(hot);Slots hs{he,{}};Frontier hf(hs);
    he.add(p(hot,"Resume",{p(hot,"Loop",{v(0)}),v(1)}),p(hot,"Commit",{p(hot,"Yield",{p(hot,"Loop",{v(0)})}),v(1)}));
    he.add(p(hot,"Resume",{p(hot,"Other"),v(0)}),p(hot,"Commit",{p(hot,"Done",{p(hot,"Other")}),v(0)}));
    hs.set("state",hot.atom("State"));auto h=hf.spawn("hot",hot.term("Loop",{hot.atom("Token")}),{"state"});
    auto budget=hf.pump(300);
    check(budget.turns==300&&!budget.idle&&hf.tasks[h].state==TaskState::Ready&&hf.stats.commits==300,"bounded pump yields control even for infinite coroutine");
    if(he.native_enabled)check(he.group_calls>0&&he.native_calls>0,"scheduled turns execute generated grouped native code");
    else check(true,"scheduled turns use portable fallback");
    hf.cancel(h);
    // Explicitly verify same behavior when native and index are disabled.
    auto equivalence=[](WakeMode m,Backend b){
        Arena ar;Engine en(ar,b);Slots sl{en,{}};Frontier fr(sl,m);
        en.add(p(ar,"Resume",{p(ar,"Watch"),p(ar,"Signal",{v(0)})}),p(ar,"Commit",{p(ar,"Done",{v(0)}),p(ar,"Empty")}));
        auto em=ar.atom("Empty");sl.set("a",em);sl.set("b",em);fr.spawn("a",ar.atom("Watch"),{"a"});fr.spawn("b",ar.atom("Watch"),{"b"});fr.pump(10);
        sl.set("b",ar.term("Signal",{ar.atom("B")}));fr.pump(10);sl.set("a",ar.term("Signal",{ar.atom("A")}));fr.pump(10);
        return fr.describe(0)+"|"+fr.describe(1)+"|"+ar.show(sl.get("a"))+"|"+ar.show(sl.get("b"))+"|"+std::to_string(fr.tick);
    };
    check(equivalence(WakeMode::Indexed,Backend::Native)==equivalence(WakeMode::Scan,Backend::Interpreted)&&equivalence(WakeMode::Indexed,Backend::Compiled)==equivalence(WakeMode::Indexed,Backend::Native),"frontier scheduler scan/indexed and backend equivalence");
}
struct SchedulerBench {double setup,ms;uint64_t checks,attempts,wakes,checksum;};
SchedulerBench scheduler_trial(size_t tasks,size_t events,bool dense,WakeMode mode){
    auto start=std::chrono::steady_clock::now();Arena a;Engine e(a);Slots slots{e,{}};Frontier f(slots,mode);
    e.add(p(a,"Resume",{p(a,"Watch"),p(a,"Signal",{v(0)})}),p(a,"Commit",{p(a,"Done",{v(0)}),p(a,"Signal",{v(0)})}));
    Id empty=a.atom("Empty"),state=a.atom("Watch"),payload=a.atom("Payload"),signal=a.term("Signal",{payload});
    if(dense)slots.set("shared",empty);
    for(size_t i=0;i<tasks;++i){
        std::string name="S"+std::to_string(i);if(!dense)slots.set(name,empty);
        f.spawn("T"+std::to_string(i),state,{dense?"shared":name});
    }
    f.pump(tasks);if(f.parked.size()!=tasks)throw std::runtime_error("benchmark setup failed");
    auto begin=std::chrono::steady_clock::now();uint64_t base=f.stats.attempts;
    if(dense){slots.set("shared",signal);f.pump(tasks);}
    else for(size_t i=0;i<events;++i){slots.set("S"+std::to_string(i),signal);f.pump(1);}
    auto end=std::chrono::steady_clock::now();
    uint64_t checksum=0,expected=dense?tasks:events;
    for(size_t i=0;i<tasks;++i)if(f.tasks[i].state==TaskState::Done&&f.tasks[i].continuation==payload)checksum+=i+1;
    if(checksum!=expected*(expected+1)/2||f.stats.attempts-base!=expected||f.stats.wakes!=expected||f.stats.faults!=0)throw std::runtime_error("scheduler benchmark mismatch");
    benchmark_sink=checksum;
    return {std::chrono::duration<double,std::milli>(begin-start).count(),std::chrono::duration<double,std::milli>(end-begin).count(),f.stats.watch_checks,f.stats.attempts-base,f.stats.wakes,checksum};
}
void scheduler_benchmark(size_t count){
    size_t n=std::min<size_t>(count,2048),events=std::min<size_t>(n,256);
    for(bool dense:{false,true}){
        std::array<std::vector<double>,2> samples,setup;std::array<SchedulerBench,2> last{};
        auto run=[&](size_t i){return scheduler_trial(n,events,dense,i==0?WakeMode::Scan:WakeMode::Indexed);};
        run(0);run(1);
        for(int r=0;r<7;++r)for(int j=0;j<2;++j){size_t i=r%2?1-j:j;last[i]=run(i);samples[i].push_back(last[i].ms);setup[i].push_back(last[i].setup);}
        if(last[0].checksum!=last[1].checksum||last[0].attempts!=last[1].attempts)throw std::runtime_error("scheduler backends disagree");
        std::cout<<"\nFrontier benchmark: "<<n<<" parked continuations, "<<(dense?1:events)<<" publications ("<<(dense?"dense":"sparse")<<"), seven runs, ms\n";
        for(size_t i=0;i<2;++i){
            report_samples(i==0?"Full waiter scan":"Indexed frontier",samples[i]);std::sort(setup[i].begin(),setup[i].end());
            std::cout<<"    setup median="<<setup[i][3]<<" ms; watcher visits="<<last[i].checks<<"; actual turns="<<last[i].attempts<<"; wakes="<<last[i].wakes<<"; checksum="<<last[i].checksum<<'\n';
        }
    }
}
