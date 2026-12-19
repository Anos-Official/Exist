#pragma once
void modifier_concurrent_tests(){
    {
        Arena a;Engine e(a,Backend::Compiled);Slots s{e,{}};Frontier f(s);Batches b(e);DataBank data;Modifiers m(s,f,b,data);f.workers(4);
        e.add(p(a,"Job",{v(0)}),p(a,"Done",{v(0)}));
        auto payload=a.atom("X");std::vector<Id> input;input.reserve(8192);
        for(size_t i=0;i<8192;++i)input.push_back(a.term("Job",{payload}));
        b.set("source",input);m.pipeline("source","one");
        check(m.stats().find("team_peak=4")!=std::string::npos&&b.get("one").size()==8192&&a.show(b.get("one").back())=="Done(X)","four Worker modifiers collaborate on one task");
        b.set("other",std::vector<Id>(input.begin()+4096,input.end()));
        m.enqueue("one","source","out1");m.enqueue("two","other","out2");
        b.push("source",a.atom("Later"));b.drop("other");
        auto roots=m.roots();auto batchroots=b.roots();roots.insert(roots.end(),batchroots.begin(),batchroots.end());s.collect(roots);
        check(m.pump_pipelines(2)==2&&b.get("out1").size()==8192&&b.get("out2").size()==4096,"concurrent pipeline wave uses submission snapshots across mutation and GC");
        check(b.executor.stats.unique==8192&&b.executor.stats.items==12288,"pipeline wave shares exact-handle deduplication across inputs");
        bool correct=true;for(size_t i=0;i<4096;++i)correct&=b.get("out1")[4096+i]==b.get("out2")[i];
        check(correct&&m.stats().find("pipeline_peak=2")!=std::string::npos,"concurrent pipeline output preserves order and shared result identity");
        m.enqueue("alias1","source","x");m.enqueue("alias2","source","y");
        check(m.pump_pipelines(2)==2&&b.snapshot("x").shares(b.snapshot("y")),"identical queued snapshots execute and publish without copying results twice");
        b.set("separate",b.get("source"));m.enqueue("same1","source","x");m.enqueue("same2","separate","y");
        check(m.pump_pipelines(2)==2&&b.snapshot("x").shares(b.snapshot("y")),"equal handle sequences in distinct snapshots share one execution");
        m.enqueue("cancel","source","x");bool duplicate=false;try{m.enqueue("bad","source","x");}catch(...){duplicate=true;}
        check(duplicate&&m.cancel_pipeline("cancel")&&m.pump_pipelines(2)==0,"pipeline reservation rejects duplicate destinations and cancellation releases queue");
        m.enqueue("first","source","a");m.enqueue("second","source","b");
        check(m.pump_pipelines(1)==1&&m.pipeline_status().find("second")!=std::string::npos&&m.pump_pipelines(1)==1,"pipeline pump respects logical job budget");
    }
    {
        Arena a;Engine e(a,Backend::Compiled);Slots s{e,{}};Frontier f(s);Batches b(e);DataBank data;Modifiers m(s,f,b,data);f.workers(4);
        e.add(p(a,"Same",{v(0),v(0)}),p(a,"Yes"));
        auto atom=a.atom("Leaf");Id x=atom,y=atom;
        for(size_t i=0;i<514;++i){x=a.term("U",{x});y=a.term("U",{y});}
        b.set("good",{a.term("Same",{x,x})});b.set("bad",{a.term("Same",{x,y})});
        b.set("first",{atom});b.set("second",{atom});
        m.enqueue("good","good","first");m.enqueue("bad","bad","second");
        bool failed=false;try{m.pump_pipelines(2);}catch(...){failed=true;}
        check(failed&&b.get("first").front()==atom&&b.get("second").front()==atom&&m.pipeline_status().find("pending=2")!=std::string::npos,"pipeline wave fault leaves every destination and queued job unchanged");
        check(m.cancel_pipeline("bad")&&m.pump_pipelines(1)==1&&b.get("first").front()==a.atom("Yes"),"failed concurrent wave can retry after cancelling faulty job");
        bool invalid=false;try{b.set_many({{"first",Batches::Snapshot({atom})},{"second",Batches::Snapshot({NONE})}});}catch(...){invalid=true;}
        check(invalid&&b.get("first").front()==a.atom("Yes")&&b.get("second").front()==atom,"atomic batch publication validates all destinations before commit");
    }
    {
        Arena a;Engine e(a,Backend::Adaptive);Slots s{e,{}};Frontier f(s);Batches b(e);DataBank data;Modifiers m(s,f,b,data);
        e.add(p(a,"Task",{v(0)}),p(a,"Ready"));
        auto input=a.term("Task",{a.atom("X")});b.set("source",std::vector<Id>(1024,input));
        m.pipeline("source","warm");m.enqueue("cached","source","cached");m.enqueue("cached2","source","cached2");
        check(m.pump_pipelines(2)==2&&b.snapshot("cached").shares(b.snapshot("warm"))&&b.snapshot("cached2").shares(b.snapshot("warm")),"concurrent pipelines reuse Banker cache without executing Worker again");
    }
}
void modifier_concurrent_benchmark(){
    // Shared input handles across distinct snapshots: expensive rules are
    // dispatched once per wave. Compare sequential and concurrent submission.
    std::vector<double> sequential,concurrent;
    for(int i=0;i<7;++i){
        Arena a;Engine e(a,Backend::Native);Slots s{e,{}};Frontier f(s);Batches b(e);DataBank data;Modifiers m(s,f,b,data);f.workers(4);
        for(size_t r=0;r<64;++r)e.add(p(a,"Job",{p(a,"Key",{p(a,"K"+std::to_string(r))}),v(0)}),p(a,"Result"+std::to_string(r)));
        std::vector<Id> input;input.reserve(50000);
        std::vector<Id> keys;for(size_t r=0;r<64;++r)keys.push_back(a.term("Key",{a.atom("K"+std::to_string(r))}));
        auto payload=a.atom("X");
        for(size_t j=0;j<50000;++j)input.push_back(a.term("Job",{keys[j%64],payload}));
        b.set("left",input);b.set("right",input);
        for(size_t warm=0;warm<4;++warm)m.pipeline(warm%2?"right":"left","warm");
        auto start=std::chrono::steady_clock::now();
        m.pipeline("left","a");m.pipeline("right","b");
        auto mid=std::chrono::steady_clock::now();
        m.enqueue("a","left","c");m.enqueue("b","right","d");m.pump_pipelines(2);
        auto end=std::chrono::steady_clock::now();
        if(b.get("a")!=b.get("c")||b.get("b")!=b.get("d"))throw std::runtime_error("concurrent modifier benchmark mismatch");
        sequential.push_back(std::chrono::duration<double,std::milli>(mid-start).count());
        concurrent.push_back(std::chrono::duration<double,std::milli>(end-mid).count());
    }
    std::cout<<"\nConcurrent Modifier pipelines: two 50000-item batches with equal handle sequences, 64 ordered rules, 7 runs (ms)\n";
    report_samples("Sequential pipelines",sequential);report_samples("Concurrent wave",concurrent);
}
