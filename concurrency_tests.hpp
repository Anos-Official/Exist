#pragma once
void concurrency_tests(){
    {
        Arena a;Engine e(a,Backend::Compiled);Slots s{e,{}};Frontier f(s);f.workers(4);
        auto P=[&](const std::string& n,std::initializer_list<Expr> args={}){return p(a,n,args);};
        e.add(P("Resume",{P("Work"),v(0)}),P("Commit",{P("Done",{P("Result",{v(0)})}),P("New",{v(0)})}));
        e.add(P("Resume",{P("Bad"),v(0)}),P("Commit",{P("Invalid"),P("Corrupt")}));
        s.set("a",a.atom("A"));s.set("b",a.atom("B"));s.set("c",a.atom("C"));
        auto x=f.spawn("x",a.atom("Work"),{"a"},true),y=f.spawn("y",a.atom("Work"),{"b"},true);
        auto z=f.spawn("z",a.atom("Bad"),{"c"},true);
        auto w=f.spawn("w",a.atom("Missing"),{},true);
        f.pump(4);
        check(f.stats.waves==1&&f.stats.max_width==4&&f.stats.parallel_turns==4,"Strand four real worker lanes prepare one wave");
        check(f.tasks[x].state==TaskState::Done&&f.tasks[y].state==TaskState::Done&&a.show(s.get("a"))=="New(A)"&&a.show(s.get("b"))=="New(B)","Strand staged output remapping");
        check(f.tasks[z].state==TaskState::Faulted&&a.show(s.get("c"))=="C"&&f.tasks[w].state==TaskState::Waiting,"Strand faults and unmatched continuations isolated");
        f.collect();check(a.show(f.tasks[x].continuation)=="Result(A)","Strand roots survive collection");
    }
    auto trial=[](size_t workers){
        Arena a;Engine e(a,Backend::Compiled);Slots s{e,{}};Frontier f(s);f.workers(workers);
        auto P=[&](const std::string& n,std::initializer_list<Expr> args={}){return p(a,n,args);};
        e.add(P("Resume",{P("Apply"),v(0)}),P("Commit",{P("Done",{v(0)}),P("Next",{v(0)})}));
        e.add(P("Resume",{P("Delay"),v(0)}),P("Commit",{P("After",{P("2"),P("Apply")}),v(0)}));
        e.add(P("Resume",{P("Forker"),v(0)}),P("Commit",{P("Fork",{P("Apply"),P("Apply")}),v(0)}));
        s.set("a",a.atom("A"));s.set("b",a.atom("B"));s.set("c",a.atom("C"));
        f.spawn("one",a.atom("Apply"),{"a"},true);
        f.spawn("two",a.atom("Apply"),{"b"},true);
        f.spawn("three",a.atom("Apply"),{"a"},true);
        f.spawn("four",a.atom("Delay"),{"c"},true);
        f.spawn("five",a.atom("Forker"),{"b"},true);
        f.pump(2);f.collect();f.pump(20);
        std::string result=a.show(s.get("a"))+a.show(s.get("b"))+a.show(s.get("c"))+std::to_string(f.tick);
        for(size_t i=0;i<f.tasks.size();++i){result+=f.describe(i);if(!f.tasks[i].threaded)throw std::runtime_error("fork lost thread mode");}
        if(workers>1&&(!f.stats.waves||!f.stats.conflicts))throw std::runtime_error("expected waves and conflicts");
        return result;
    };
    check(trial(1)==trial(4),"Strand serial and parallel agree through conflicts, timers, fork, GC and pump budgets");
    {
        Arena a;Engine e(a,Backend::Compiled);Slots s{e,{}};Frontier f(s);
        e.add(v(0),p(a,"Commit",{p(a,"Done",{p(a,"Fallback")})}));
        auto x=f.spawn("x",a.atom("A"),{},true),y=f.spawn("y",a.atom("B"),{},true);f.pump(2);
        check(!f.stats.waves&&a.show(f.tasks[x].continuation)=="Fallback"&&a.show(f.tasks[y].continuation)=="Fallback","Strand wildcard uses ordered serial fallback");
    }
    {
        Arena a;Engine e(a);Slots s{e,{}};Frontier f(s);Depth d(e);
        auto P=[&](const std::string& n,std::initializer_list<Expr> args={}){return p(a,n,args);};
        auto hit=a.term("Need",{a.atom("X"),a.atom("X")});
        auto root=a.term("Tree",{a.term("Left",{a.atom("Dead"),hit}),hit});
        auto goal=P("Need",{v(0),v(0)});
        auto r=d.search(root,goal);
        check(r.state==DepthState::Found&&r.path==std::vector<size_t>{0,1}&&r.visits==4,"Depth follows first matching branch and repeated variables");
        check(d.search(root,P("Tree",{v(0),v(1)})).path.empty(),"Depth tests root first");
        check(d.search(root,goal,false,2).state==DepthState::Budget&&d.search(root,goal,false,100,0).state==DepthState::DepthLimit,"Depth visit and level limits");
        check(d.search(root,P("Absent")).state==DepthState::Exhausted,"Depth exhausted distinct from limits");
        s.set("tree",root);
        e.add(P("Resume",{P("Observe"),P("Tree",{P("Left",{P("Dead"),P("Fixed",{v(0)})}),v(1)})}),P("Commit",{P("Done",{v(0)}),P("Tree",{P("Left",{P("Dead"),P("Fixed",{v(0)})}),v(1)})}));
        auto observer=f.spawn("observer",a.atom("Observe"),{"tree"});f.pump(1);
        check(d.edit(s,"tree",goal,P("Fixed",{v(0)}),1).state==DepthState::Budget&&s.get("tree")==root,"Depth failed edit leaves slot unchanged");
        d.edit(s,"tree",goal,P("Fixed",{v(0)}));f.pump(1);
        check(a.show(s.get("tree"))=="Tree(Left(Dead, Fixed(X)), Need(X, X))"&&f.tasks[observer].state==TaskState::Done,"Depth edits only selected occurrence and wakes dependent coroutine");
        bool rejected=false;try{d.edit(s,"tree",goal,v(1));}catch(const std::exception&){rejected=true;}
        check(rejected,"Depth rejects unbound replacement");
        e.add(P("Expand",{P("Start")}),P("Branch",{P("Dead"),P("Middle")}));
        e.add(P("Expand",{P("Middle")}),P("Branch",{P("Target",{P("X")})}));
        e.add(P("Expand",{P("Loop")}),P("Branch",{P("Loop")}));
        auto expanded=d.search(a.atom("Start"),P("Target",{v(0)}),true);
        check(expanded.state==DepthState::Found&&expanded.path==std::vector<size_t>{1,0},"Depth rule-generated branches backtrack after dead end");
        check(d.search(a.atom("Loop"),P("Missing"),true,100,5).state==DepthState::DepthLimit,"Depth cyclic expansion bounded");
    }
}
struct StrandBench {double ms;uint64_t waves,checksum;};
StrandBench strand_trial(size_t workers,size_t n){
    Arena a;Engine e(a,Backend::Compiled);Slots s{e,{}};Frontier f(s);f.workers(workers);
    e.add(p(a,"Resume",{p(a,"Check",{v(0),v(0)})}),p(a,"Commit",{p(a,"Done",{p(a,"Equal")})}));
    Id x=a.atom("Leaf"),y=x;
    for(int i=0;i<15;++i){x=a.term("Pair",{x,x});y=a.term("Pair",{y,y});}
    Id task=a.term("Check",{x,y});
    for(size_t i=0;i<n;++i)f.spawn("T"+std::to_string(i),task,{},true);
    auto start=std::chrono::steady_clock::now();f.pump(n);auto end=std::chrono::steady_clock::now();
    uint64_t checksum=0;
    for(size_t i=0;i<n;++i)if(f.tasks[i].state==TaskState::Done&&f.tasks[i].continuation==a.atom("Equal"))checksum+=i+1;
    if(checksum!=n*(n+1)/2)throw std::runtime_error("Strand benchmark mismatch");
    return {std::chrono::duration<double,std::milli>(end-start).count(),f.stats.waves,checksum};
}
void concurrency_benchmark(size_t n){
    n=std::min<size_t>(n,128);
    std::cout<<"\nStrand benchmark: "<<n<<" independent deep structural comparisons; 7 runs, ms, includes worker startup\n";
    for(size_t count:{1u,2u,4u}){
        std::vector<double> samples;StrandBench last{};
        for(int j=0;j<7;++j){last=strand_trial(count,n);samples.push_back(last.ms);}
        report_samples((std::to_string(count)+" worker(s)").c_str(),samples);
        std::cout<<"    waves="<<last.waves<<"; checksum="<<last.checksum<<'\n';
    }
}
