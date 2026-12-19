#pragma once
void feature091_tests(){
    {
        Arena a;Engine e(a,Backend::Adaptive);auto x=a.atom("X");
        e.add(p(a,"Start",{v(0)}),p(a,"Box",{p(a,"Inner",{v(0)})}));
        e.add(p(a,"Inner",{v(0)}),p(a,"End",{v(0)}));
        auto root=a.term("Start",{x});auto plan=e.trace_plan(root,true);
        check(plan&&plan->steps==2&&a.show(e.normalize(root))=="Box(End(X))","guarded trace compiles nested leftmost rewrite");
        e.add(p(a,"Loop",{v(0)}),p(a,"Loop",{p(a,"Wrap",{v(0)})}));
        auto loop=a.term("Loop",{x});plan=e.trace_plan(loop,true);
        check(plan&&plan->steps==16,"bounded loop trace unrolls without assuming termination");
        bool stopped=false;try{e.normalize(loop,20);}catch(...){stopped=true;}check(stopped,"loop trace obeys logical budget");
    }
    {
        Arena a;Engine e(a,Backend::Compiled);
        e.add(p(a,"Start",{p(a,"Special")}),p(a,"Other"));
        e.add(p(a,"Start",{v(0)}),p(a,"Next",{v(0)}));
        e.add(p(a,"Next",{v(0)}),p(a,"End",{v(0)}));
        auto root=a.term("Start",{a.atom("X")});auto trace=e.trace_plan(root,true);
        check(trace&&a.show(e.normalize(root))=="End(X)","multi-rule trace chooses observed branch");
        check(a.show(e.normalize(a.term("Start",{a.atom("Special")})))=="Other","trace deoptimizes for earlier priority match");
    }
    {
        Arena a;Engine e(a,Backend::Compiled);Slots s{e,{}};StateBank bank(s);Searches search(e,bank);LanePool lanes(4);
        auto root=a.term("Tree",{a.term("Deep",{a.term("Hit",{a.atom("A")})}),a.term("Hit",{a.atom("B")})});
        search.start("p",root,p(a,"Hit",{v(0)}),Searches::Order::BFS,false,false,32);
        search.start("s",root,p(a,"Hit",{v(0)}),Searches::Order::BFS,false,false,32);
        auto one=search.pump("p",100,&lanes),two=search.pump("s",100);
        check(one==two&&search.sessions.at("p").parallel_waves>0,"parallel resumable BFS preserves serial winner and visits");
        check(search.pump("p",100,&lanes)==search.pump("s",100),"parallel BFS continuation preserves second match");
        e.add(p(a,"Expand",{p(a,"Root")}),p(a,"Branch",{p(a,"A"),p(a,"B")}));
        e.add(p(a,"Expand",{p(a,"A")}),p(a,"Branch",{p(a,"Hit",{p(a,"One")})}));
        e.add(p(a,"Expand",{p(a,"B")}),p(a,"Branch",{p(a,"Hit",{p(a,"Two")})}));
        search.start("gen",a.atom("Root"),p(a,"Hit",{v(0)}),Searches::Order::BFS,true,false,32);
        check(search.pump("gen",100,&lanes).find("Hit(One)")!=std::string::npos&&search.sessions.at("gen").parallel_waves>0,"parallel generated BFS imports ordered private expansions");
    }
    {
        Arena a;Engine e(a,Backend::Compiled);Slots s{e,{}};Frontier f(s);
        e.add(p(a,"Resume",{p(a,"Parent")}),p(a,"Commit",{p(a,"Join",{p(a,"child"),p(a,"Continue")})}));
        e.add(p(a,"Resume",{p(a,"Child")}),p(a,"Commit",{p(a,"Done",{p(a,"Result")})}));
        e.add(p(a,"Resume",{p(a,"Joined",{v(0),p(a,"Continue")})}),p(a,"Commit",{p(a,"Done",{v(0)})}));
        auto parent=f.spawn("parent",a.atom("Parent"));f.spawn("child",a.atom("Child"));f.pump(1);
        check(f.tasks[parent].state==TaskState::Waiting&&!f.wake(parent),"coroutine join suspends until target completes");
        f.pump(10);check(f.tasks[parent].state==TaskState::Done&&a.show(f.tasks[parent].continuation)=="Result","coroutine join propagates target result");
        auto parent2=f.spawn("other",a.atom("Parent"));f.pump(10);check(f.tasks[parent2].state==TaskState::Done,"joining already completed target resumes immediately");
    }
    {
        Arena a;Engine e(a,Backend::Native);Slots s{e,{}};Frontier f(s);f.workers(4);f.speculative=true;
        e.add(p(a,"Resume",{p(a,"Work"),v(0)}),p(a,"Commit",{p(a,"Done",{p(a,"Ok")}),p(a,"S",{v(0)})}));
        s.set("shared",a.atom("Zero"));
        for(size_t i=0;i<8;++i)f.spawn("t"+std::to_string(i),a.atom("Work"),{"shared"},true);
        f.pump(8);check(f.speculative_retries==7&&f.stats.parallel_turns==8,"speculative Strand overlap validates versions and retries stale jobs");
        Id root=s.get("shared");for(size_t i=0;i<8;++i)root=a.nodes[root].args[0];check(a.show(root)=="Zero","speculative retries preserve serial update semantics");
    }
    {
        DataBank data;LanePool lanes(4);data.float_fill("a",100,101,2.5);data.float_map("a","b","mul",2,lanes);
        check(data.float_sum("b")==50500,"tiled SIMD float Field map handles vector tail");
        data.float_map("a","c","add",0,lanes,"b");check(data.float_sum("c")==75750,"float Field zip supports two vector inputs");
        bool failed=false;try{data.float_map("a","b","div",0,lanes);}catch(...){failed=true;}check(failed&&data.float_sum("b")==50500,"nonfinite SIMD result rolls back destination");
        Arena a;Engine e(a,Backend::Adaptive);e.intrinsics=true;
        auto x=a.term("Int",{a.atom("6")}),y=a.term("Int",{a.atom("7")});
        auto compute=a.term("Compute",{a.atom("mul"),x,y});
        check(a.show(e.normalize(compute))=="Int(42)","typed structural arithmetic participates in normal reduction");
        BatchExecutor batch(e);auto values=batch.apply({compute,compute},lanes);check(a.show(values[1])=="Int(42)","typed rules retain batch semantics");
    }
    {
        Arena a;Engine e(a);Slots s{e,{}};Systems systems(s);systems.channel("c",2,"count");auto msg=a.atom("M");
        a.node_limit=a.live();bool fail=false;try{systems.send("c",msg);}catch(...){fail=true;}
        a.node_limit=1000000;check(fail&&!systems.recv("c","msg"),"channel send allocation failure leaves queue unchanged");
        systems.send("c",msg);a.node_limit=a.live();fail=false;try{systems.recv("c","msg");}catch(...){fail=true;}
        a.node_limit=1000000;check(fail&&systems.recv("c","msg")&&s.get("msg")==msg,"channel receive allocation failure leaves queue unchanged");
        systems.register_adapter("reverse",exa_reverse_buffer);AsyncHost host(systems,{});
        host.adapter("job","reverse",{1,2,3});check(host.poll("job",true).value()==DataBank::Buffer({3,2,1}),"async host callback returns buffer");
        bool denied=false;try{host.network("net",{});}catch(...){denied=true;}check(denied,"network requires explicit loopback capability");
    }

    {
        Arena a;Engine e(a);Slots s{e,{}};EventJournal audit(s);s.set("a",a.atom("A"));audit.start();
        Id roots[]{a.atom("B"),a.atom("C")};s.commit_creating({"a","b"},roots);
        s.set("b",a.atom("D"));s.collect(audit.roots());
        check(audit.size()==2&&audit.verify(),"atomic publication journal replays ordered versions across GC");
        e.add(p(a,"Pair",{v(0),v(0)}),v(0));
        check(disassemble(e).find("EQ")!=std::string::npos,"disassembler describes repeated-variable tests");
    }
    {
        Arena a;Engine e(a);Slots s{e,{}};Frontier f(s);
        auto cons=[&](Expr x,Expr y){return p(a,"TxnCons",{x,y});};
        auto list=[&](Expr x,Expr y,Expr z,Expr w){return cons(x,cons(y,cons(z,cons(w,p(a,"TxnNil")))));};
        for(auto n:{"a","b","c","d"})s.set(n,a.atom(n));
        e.add(p(a,"ResumeTxn",{p(a,"Rotate"),list(v(0),v(1),v(2),v(3))}),p(a,"CommitTxn",{p(a,"Done",{p(a,"OK")}),list(v(1),v(2),v(3),v(0))}));
        auto txn=f.spawn("wide",a.atom("Rotate"),{"a","b","c","d"},false,true);f.pump(1);
        check(f.tasks[txn].state==TaskState::Done&&a.show(s.get("a"))=="b"&&a.show(s.get("d"))=="a","wide coroutine atomically rotates four slots");
        e.add(p(a,"ResumeTxn",{p(a,"Bad"),v(0)}),p(a,"CommitTxn",{p(a,"Done",{p(a,"OK")}),p(a,"TxnNil")}));
        auto bad=f.spawn("bad",a.atom("Bad"),{"a","b","c","d"},false,true);f.pump(1);
        check(f.tasks[bad].state==TaskState::Faulted&&a.show(s.get("a"))=="b"&&a.show(s.get("d"))=="a","wide transaction rejects malformed output before publication");
    }
}
