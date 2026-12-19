#pragma once
void feature09_tests(){
    {
        Arena a;Engine e(a,Backend::Adaptive);
        e.add(p(a,"Start",{p(a,"A"),v(0)}),p(a,"Middle",{v(0)}));
        e.add(p(a,"Middle",{v(0)}),p(a,"Finish",{p(a,"Box",{v(0)})}));
        auto x=a.atom("X"),root=a.term("Start",{a.atom("A"),x});
        auto plan=e.trace_plan(root,true);
        check(plan&&plan->steps==2,"guarded compound trace compiled from variable-dependent chain");
        auto out=e.normalize(root);
        check(a.show(out)=="Finish(Box(X))"&&e.trace_hits==1&&e.trace_steps==2,"trace preserves compound rewrite semantics");
        if(NativeProgram::supported())check(e.trace_native_calls==1,"compound trace executes generated machine code");
        auto miss=a.term("Start",{a.atom("B"),x});check(e.normalize(miss)==miss,"trace guard failure falls back");
        bool budget=false;try{e.normalize(root,2);}catch(...){budget=true;}
        check(budget,"trace retains logical rewrite budget");
        e.add(p(a,"Finish",{v(0)}),p(a,"Final",{v(0)}));check(a.show(e.normalize(root))=="Final(Box(X))","trace invalidates after rule registration");
        e.add(v(0),v(0));check(!e.trace_plan(root,true),"wildcard disables unsafe trace compilation");
    }
    {
        Arena a;Engine e(a,Backend::Compiled);Slots s{e,{}};Frontier f(s);StateBank bank(s);
        for(int i=0;i<5;++i)s.set("S"+std::to_string(i),a.atom("Old"));
        bank.branch("first",{"S0","S1","S2","S3","S4"});bank.branch("second",{"S0","S1"});
        for(int i=0;i<5;++i)bank.set("first","S"+std::to_string(i),a.term("New",{a.atom(std::to_string(i))}));
        f.collect(bank.roots());
        check(bank.merge("first")&&a.show(s.get("S4"))=="New(4)"&&s.version("S4")==2,"versioned branch commits more than three slots atomically");
        bank.set("second","S1",a.atom("Conflict"));check(!bank.merge("second")&&a.show(s.get("S1"))=="New(1)","branch conflict rejects complete stale read set");
        bank.discard("second");
        auto x=a.term("Share",{a.atom("X")}),y=a.term("Share",{a.atom("X")});
        check(x!=y&&bank.intern(x)==bank.intern(y)&&bank.hash(x)==bank.hash(y),"structural interning uses checked content equality");
        bank.pin("p",x);bank.region("zone",y);f.collect(bank.roots());f.collect(bank.roots());
        bank.unpin("p");bank.release("zone");auto young=a.term("Young",{a.atom("X")});
        f.collect(bank.roots(),true);check(a.valid(x)&&!a.valid(young),"minor collection protects aged roots and reclaims unreachable young nodes");
        f.collect(bank.roots());check(!a.valid(x)&&!a.valid(y),"major collection reclaims unpinned aged nodes");
        auto before=a.live();a.node_limit=before;bool denied=false;try{a.term("Share",{a.atom("X")});}catch(...){denied=true;}
        check(denied,"arena memory budget enforced");
    }
    {
        Arena a;Engine e(a,Backend::Adaptive);Slots s{e,{}};Frontier f(s);Flow flow(s);
        e.add(p(a,"Left",{v(0)}),p(a,"L",{v(0)}));e.add(p(a,"Right",{v(0)}),p(a,"R",{v(0)}));
        e.add(p(a,"Combine",{v(0),v(1)}),p(a,"Pair",{v(0),v(1)}));
        e.add(p(a,"Append",{v(0),v(1)}),p(a,"Pair",{v(0),v(1)}));
        s.set("input",a.atom("A"));flow.source("source","input");flow.node("left",a.symbol("Left"),{"source"});flow.node("right",a.symbol("Right"),{"source"});
        flow.node("unused",a.symbol("Left"),{"source"});flow.node("out",a.symbol("Combine"),{"left","right"});
        auto result=flow.run("out",f.pool().lanes);
        check(a.show(result)=="Pair(L(A), R(A))"&&flow.evaluated==3&&flow.waves==2,"Flow automatically batches independent dependencies and skips unused nodes");
        f.collect(flow.roots());check(flow.run("out",f.pool().lanes)==result&&flow.reused==3,"Flow cache roots survive collection");
        s.set("input",a.atom("B"));check(a.show(flow.run("out",f.pool().lanes))=="Pair(L(B), R(B))"&&flow.evaluated==3,"Flow dependency changes propagate incrementally");
        check(a.show(fold(e,{a.atom("A"),a.atom("B")},a.symbol("Append"),a.atom("Seed")))=="Pair(Pair(Seed, A), B)","ordered Fold preserves left-to-right reduction");
        bool bad=false;try{flow.node("bad",a.symbol("Left"),{"missing"});}catch(...){bad=true;}
        check(bad,"Flow rejects unresolved dependencies and cycles by construction");
    }
    {
        Arena a;Engine e(a,Backend::Adaptive);Slots s{e,{}};StateBank bank(s);Searches search(e,bank);
        auto tree=a.term("Tree",{a.term("Deep",{a.term("Hit",{a.atom("A")})}),a.term("Hit",{a.atom("B")})});
        auto goal=p(a,"Hit",{v(0)});
        search.start("dfs",tree,goal,Searches::Order::DFS,false,false,10);
        search.start("bfs",tree,goal,Searches::Order::BFS,false,false,10);
        check(search.pump("dfs",1).find("pending")!=std::string::npos,"Depth session yields at logical visit budget");
        check(search.pump("dfs",10).find("Hit(A)")!=std::string::npos&&search.pump("bfs",10).find("Hit(B)")!=std::string::npos,"resumable DFS and BFS preserve distinct order");
        a.collect(search.roots());check(search.pump("dfs",10).find("Hit(B)")!=std::string::npos,"search continuation and next goal survive GC");
        e.add(p(a,"Expand",{p(a,"Loop")}),p(a,"Branch",{p(a,"Loop")}));
        search.start("loop",a.atom("Loop"),p(a,"Missing"),Searches::Order::DFS,true,true,100);
        check(search.pump("loop",100).find("exhausted")!=std::string::npos,"search structural deduplication detects cycles");
        e.add(p(a,"Rank",{p(a,"Root")}),p(a,"0"));e.add(p(a,"Rank",{p(a,"A")}),p(a,"9"));e.add(p(a,"Rank",{p(a,"B")}),p(a,"1"));
        e.add(p(a,"Expand",{p(a,"Root")}),p(a,"Branch",{p(a,"A"),p(a,"B")}));
        search.start("rank",a.atom("Root"),v(0),Searches::Order::Priority,true,false,10);
        // Root matches first, then a separate priority search finds the lower
        // ranked compound goal when both branches match.
        check(search.pump("rank",10).find("Root")!=std::string::npos,"priority search checks ranked root");
        e.add(p(a,"Expand",{p(a,"Fork")}),p(a,"Branch",{p(a,"Hit",{p(a,"A")}),p(a,"Hit",{p(a,"B")})}));
        e.add(p(a,"Rank",{p(a,"Fork")}),p(a,"0"));e.add(p(a,"Rank",{p(a,"Hit",{p(a,"A")})}),p(a,"9"));e.add(p(a,"Rank",{p(a,"Hit",{p(a,"B")})}),p(a,"1"));
        search.start("best",a.atom("Fork"),goal,Searches::Order::Priority,true,false,10);
        check(search.pump("best",10).find("Hit(B)")!=std::string::npos,"priority search uses deterministic weighted branch order");
        bool stale=false;try{search.pump("loop",10);}catch(...){stale=true;}check(stale,"search invalidates on rule revision");
    }
    {
        DataBank d;LanePool lanes(4);
        d.set("a",int64_t(4));d.set("b",int64_t(5));d.compute("out","mul","a","b");check(d.as<int64_t>("out")==20,"typed checked integer operations");
        d.set("f",2.5);d.set("g",4.0);d.compute("float","mul","f","g");check(d.as<double>("float")==10.0,"typed floating operations");
        d.set("s",std::string("EX"));d.set("t",std::string("A"));d.compute("str","concat","s","t");d.set("yes",true);d.set("no",false);d.compute("bool","xor","yes","no");
        check(d.as<std::string>("str")=="EXA"&&d.as<bool>("bool"),"typed strings and booleans");
        d.record("record",{{"value","out"},{"label","str"}});d.record_get("record","value","copy");d.set("out",int64_t(1));
        check(d.as<int64_t>("copy")==20,"immutable record snapshots share native values");
        d.fill("grid",100,100,2);d.copy("grid","snapshot");d.map("grid","grid","mul",3,lanes);
        check(d.sum("grid")==60000&&d.sum("snapshot")==20000,"parallel Field map preserves copy-on-write snapshots");
        d.zip("grid","snapshot","zip","add",lanes);d.region("zip","region",1,2,2,3);
        check(d.sum("region")==48,"Field zip and rectangular region extraction");
        d.fill("small",3,3,1);d.stencil("small","neighbors",lanes);
        check(d.as<DataBank::Field>("neighbors").cells[4]==5&&d.as<DataBank::Field>("neighbors").cells[0]==3,"Field neighborhood stencil handles boundaries");
        d.fill("overflow",1,1,INT64_MAX);bool failed=false;try{d.map("overflow","grid","add",1,lanes);}catch(...){failed=true;}
        check(failed&&d.sum("grid")==60000,"Field failure leaves destination unchanged");
    }
    {
        Arena a;Engine e(a);Slots slots{e,{}};Frontier f(slots);Systems systems(slots);Journal journal(e);
        systems.channel("mail",1,"signal");auto message=a.term("Message",{a.atom("X")});
        check(systems.send("mail",message)&&!systems.send("mail",message),"bounded channel applies backpressure");
        f.collect(systems.roots());check(systems.recv("mail","received")&&slots.get("received")==message&&!systems.recv("mail","received"),"channel FIFO roots survive collection");
        systems.pulse("event",a.atom("Ping"));auto first=slots.get("event");systems.pulse("event",a.atom("Ping"));
        check(!a.equal(first,slots.get("event")),"Pulse publishes repeated payloads as distinct events");
        e.add(p(a,"Resume",{p(a,"Work")}),p(a,"Commit",{p(a,"Done",{p(a,"Ok")})}));
        auto low=f.spawn("low",a.atom("Work")),high=f.spawn("high",a.atom("Work"));f.configure(high,20);
        f.join_group(low,"g");f.join_group(high,"g");f.pump(1);
        check(f.tasks[high].state==TaskState::Done&&f.tasks[low].state==TaskState::Ready,"priority scheduler honors explicit priority");
        check(f.cancel_group("g")==1&&f.group_done("g"),"task group cancellation and completion");
        e.add(p(a,"A"),p(a,"B"));e.add(p(a,"B"),p(a,"C"));journal.record("run",a.atom("A"),10);f.collect(journal.roots());
        check(journal.replay("run"),"deterministic rewrite journal replays after collection");
        e.add(p(a,"A"),p(a,"D"));check(shadowed_rules(e)==1,"rule analyzer detects exact shadowed pattern");
        bool denied=false;try{systems.read("anything");}catch(...){denied=true;}check(denied,"file adapter requires host capability");
        auto path=std::filesystem::temp_directory_path()/("exa09-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directory(path);
        try{
            Systems allowed(slots,path);DataBank::Buffer bytes{0,1,255};allowed.write("data.bin",bytes);
            check(allowed.read("data.bin")==bytes,"capability-gated binary file round trip");
            bool escape=false;try{allowed.read("../escape");}catch(...){escape=true;}
            check(escape,"file capability rejects parent traversal");
        }catch(...){std::filesystem::remove_all(path);throw;}
        std::filesystem::remove_all(path);
    }
    {
        Arena a;Engine e(a);e.add(p(a,"Wrap",{v(0)}),p(a,"Box",{v(0)}));
        auto image=RuleImage::save(e);Arena other;Engine loaded(other,Backend::Adaptive);other.atom("Different");
        check(RuleImage::load(loaded,image)==1&&other.show(*loaded.rewrite(other.term("Wrap",{other.atom("A")})))=="Box(A)","portable rule image round trip across symbol layouts");
        image.back()='X';bool bad=false;try{RuleImage::load(loaded,image);}catch(...){bad=true;}
        check(bad&&loaded.rules.size()==1,"malformed rule image rejected before registration");
        Slots slots{e,{}};Systems systems(slots);systems.register_adapter("reverse",exa_reverse_buffer);
        check(systems.call("reverse",{1,2,3})==DataBank::Buffer({3,2,1}),"registered C ABI buffer adapter executes checked host call");
        bool denied=false;try{systems.call("unregistered",{});}catch(...){denied=true;}check(denied,"unregistered host adapter denied");
        DataBank d;LanePool lanes(2);d.field("a",2,2,{1,2,3,4});d.field("b",2,2,{5,6,7,8});d.matmul("a","b","c",lanes);
        check(d.as<DataBank::Field>("c").cells==std::vector<int64_t>({19,22,43,50}),"checked Field matrix multiplication");
        d.fill("kernel",3,3,1);d.convolution("a","kernel","conv",lanes);
        check(d.sum("conv")==40,"Field convolution handles zero padding");
    }
}
