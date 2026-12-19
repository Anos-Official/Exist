#pragma once
void modifier_tests(){
    {
        Arena a;Engine e(a,Backend::Adaptive);Slots s{e,{}};Frontier f(s);Batches b(e);DataBank data;Modifiers m(s,f,b,data);
        check(m.stats()=="modifiers automatic=on","Modifiers lazily created by adaptive controller");
        auto x=a.atom("X");auto root=a.term("Job",{x});
        e.add(p(a,"Job",{v(0)}),p(a,"Done",{v(0)}));
        b.set("in",std::vector<Id>(4096,root));f.workers(4);m.batch("in","out");
        check(m.worker().items==4096&&m.worker().broadcasts==1&&b.get("out").size()==4096&&a.show(b.get("out").front())=="Done(X)","adaptive controller delegates large batches to Worker");
        m.banker().store("snapshot",m.capture("batch","in"));auto old=b.snapshot("in");
        b.push("in",x);m.porter().publish("restored",m.banker().load("snapshot"));
        check(b.get("restored").size()==4096&&old.shares(b.snapshot("restored"))&&!old.shares(b.snapshot("in")),"Banker and Porter share batch snapshots with copy-on-write");
        data.set("src",DataBank::Buffer(10000,42));auto original=data.get("src");m.copy_data("src","dst");
        check(data.get("dst")==original&&m.porter().transfers==2,"Porter transfers immutable typed value without copying payload");
        data.set("src",DataBank::Buffer{7});check(data.get("dst")==original,"Porter destination is isolated from source replacement");
        m.banker().store("typed",m.capture("data","dst"));data.drop("dst");
        m.porter().publish("recovered",m.banker().load("typed"));
        check(data.get("recovered")==original,"Banker retains immutable typed data");
        auto input=a.term("Job",{a.atom("Y")});auto result=m.banker().transform(input);
        check(m.banker().transform(input)==result&&m.banker().hits==1,"Banker memoizes exact immutable transformations");
        auto roots=m.roots();auto batchroots=b.roots();roots.insert(roots.end(),batchroots.begin(),batchroots.end());s.collect(roots);
        auto fresh=a.term("Job",{a.atom("Z")});check(a.show(m.banker().transform(fresh))=="Done(Z)"&&m.banker().misses==2,"Banker weak memo invalidates at GC");
        auto other=a.term("Other",{x});check(m.banker().transform(other)==other,"Banker caches no-match identity");
        e.add(p(a,"Other",{v(0)}),p(a,"New",{v(0)}));
        check(a.show(m.banker().transform(other))=="New(X)","Banker memo invalidates after rule registration");
        check(a.valid(b.get("restored").front()),"Banker snapshots retain arena roots");
        bool invalid=false;try{b.set_snapshot("bad",Batches::Snapshot({NONE}));}catch(...){invalid=true;}
        check(invalid,"Porter rejects unvalidated invalid batch snapshot");
        auto previous=m.worker().jobs;
        data.fill("field",64,64,4);m.field_map("field","doubled","mul",2);
        data.float_fill("float",64,64,1.5);m.float_map("float","scaled","mul",2);
        check(data.sum("doubled")==32768&&data.float_sum("scaled")==12288&&m.worker().jobs==previous+2,"Worker automatically delegates checked integer and SIMD Fields");
        m.automatic=false;previous=m.worker().jobs;m.batch("restored","notdelegated");
        check(m.worker().jobs==previous&&b.get("notdelegated").size()==4096,"controller can disable automatic delegation without changing results");
    }
    {
        Arena a;Engine e(a,Backend::Adaptive);Slots s{e,{}};Frontier f(s);Batches b(e);DataBank data;Modifiers m(s,f,b,data);
        e.add(p(a,"Job",{v(0)}),p(a,"Done",{v(0)}));
        auto j1=a.term("Job",{a.atom("A")}),j2=a.term("Job",{a.atom("B")});
        b.set("jobs",{j1,j2,j1});
        m.route("start",ModifierRole::Director,"calculate");
        m.route("calculate",ModifierRole::Worker,"remember");
        m.route("remember",ModifierRole::Banker,"saved","deliver");
        m.route("deliver",ModifierRole::Porter,"output");
        m.director().emit("start",m.capture("batch","jobs"));b.drop("jobs");
        s.collect(m.roots());
        check(m.pump(2)==2&&m.director().queue.size()==1&&m.director().delivered==2,"Director bounded pump retains queued continuation");
        check(m.pump(2)==2&&m.director().queue.empty()&&b.describe("output")=="output size=3 [Done(A), Done(B), Done(A)]","Director routes Worker to Banker to Porter in order");
        auto saved=std::get<Batches::Snapshot>(m.banker().load("saved").value);
        check(saved.shares(b.snapshot("output")),"Director forwards shared result without copying payload");
        m.route("loop",ModifierRole::Director,"loop");m.director().emit("loop",ModifierPacket(a.atom("Loop")));
        check(m.pump(17)==17&&m.director().queue.size()==1,"Director cyclic route respects delivery budget");
        m.route("loop",ModifierRole::Porter,"final");m.pump(1);check(s.get("final")==a.atom("Loop"),"Director route replacement resumes pending event");
        m.route("fault",ModifierRole::Worker,"deliver");data.set("data",int64_t(5));m.director().emit("fault",m.capture("data","data"));
        bool fault=false;try{m.pump(1);}catch(...){fault=true;}
        check(fault&&m.director().queue.size()==1&&m.director().queue.front().topic=="fault","failed Worker packet remains queued without publication");
        m.route("fault",ModifierRole::Porter,"recovered");m.pump(1);
        check(data.as<int64_t>("recovered")==5,"Director recovers failed event after rerouting");
        data.set("big",DataBank::Buffer(1000000,1));auto packet=m.capture("data","big");
        bool full=false;try{for(size_t i=0;i<100;++i)m.banker().store("key"+std::to_string(i),packet);}catch(...){full=true;}
        check(full&&m.banker().bytes<=ModifierBanker::LIMIT&&m.banker().load("key0").bytes==packet.bytes,"Banker bounded storage preserves old entries after budget failure");
        m.route("missing",ModifierRole::Director,"notregistered");m.director().emit("missing",ModifierPacket(a.atom("Kept")));
        bool missing=false;try{m.pump(1);}catch(...){missing=true;}
        check(missing&&m.director().queue.size()==1,"Director missing destination rejects before consuming payload");
        m.director().cancel();
    }
    {
        Arena a;Engine e(a);Slots s{e,{}};Frontier f(s);Batches b(e);DataBank data;Modifiers m(s,f,b,data);
        auto value=a.atom("Value");m.route("event",ModifierRole::Porter,"slot");
        for(size_t i=0;i<ModifierDirector::MAX_QUEUE;++i)m.director().emit("event",ModifierPacket(value));
        bool full=false;
        try{m.director().emit("event",ModifierPacket(value));}catch(...){full=true;}
        check(full&&m.director().queue.size()==ModifierDirector::MAX_QUEUE,"Director backpressure rejects queue overflow");
        check(m.pump(1)==1&&s.get("slot")==value,"Director queue publishes first event FIFO");
        check(m.director().cancel()&&m.director().queue.size()==ModifierDirector::MAX_QUEUE-2,"Director cancellation releases queued payload");
        check(m.stats().find("Worker")==std::string::npos,"Director does not provision unused Worker");
        m.banker().store("value",ModifierPacket(value));m.banker().drop("value");check(m.banker().stored.empty(),"Banker releases named storage");
    }
}

void modifier_benchmark(){
    Arena a;Engine e(a,Backend::Adaptive);Slots s{e,{}};Frontier f(s);Batches b(e);DataBank data;Modifiers m(s,f,b,data);
    e.add(p(a,"Job",{v(0)}),p(a,"Done",{v(0)}));auto x=a.atom("X"),root=a.term("Job",{x});
    for(size_t i=0;i<200000;++i)a.term("Unused",{x});
    b.set("input",std::vector<Id>(100000,root));auto packet=m.capture("batch","input");
    auto& pool=f.pool().lanes;
    b.executor.apply(b.get("input"),pool);m.worker().execute(packet);
    std::vector<double> generic,worker;
    for(int i=0;i<7;++i){
        auto start=std::chrono::steady_clock::now();auto out=b.executor.apply(b.get("input"),pool);
        auto mid=std::chrono::steady_clock::now();auto fast=m.worker().execute(packet);
        auto end=std::chrono::steady_clock::now();
        if(out.size()!=100000||!a.equal(out.front(),std::get<Batches::Snapshot>(fast.value).get().back()))throw std::runtime_error("Worker benchmark mismatch");
        generic.push_back(std::chrono::duration<double,std::milli>(mid-start).count());
        worker.push_back(std::chrono::duration<double,std::milli>(end-mid).count());
    }
    std::cout<<"\nModifier benchmark: 100000 repeated handles, 200000 unrelated arena nodes, 7 runs (ms)\n";
    report_samples("Generic batch",generic);report_samples("Worker broadcast",worker);
    auto payload=DataBank::Buffer(1000000,13);data.set("original",payload);
    auto ref=m.capture("data","original");if(ref.bytes<1000000)throw std::runtime_error("Porter payload accounting mismatch");
    std::vector<double> copied,shared;
    for(int i=0;i<7;++i){
        auto start=std::chrono::steady_clock::now();data.set("copied",data.as<DataBank::Buffer>("original"));
        auto mid=std::chrono::steady_clock::now();m.porter().copy_data("original","shared");
        auto end=std::chrono::steady_clock::now();
        if(data.get("shared")!=data.get("original")||data.as<DataBank::Buffer>("copied")!=payload)throw std::runtime_error("Porter benchmark mismatch");
        copied.push_back(std::chrono::duration<double,std::milli>(mid-start).count());
        shared.push_back(std::chrono::duration<double,std::milli>(end-mid).count());
    }
    std::cout<<"\nPorter benchmark: 1 MB immutable buffer, 7 runs (ms), deep copy vs sharing\n";
    report_samples("Deep copy",copied);report_samples("Porter share",shared);
}
