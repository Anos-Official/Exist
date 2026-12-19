#pragma once
void batch_tests(){
    for(auto backend:{Backend::Interpreted,Backend::Compiled,Backend::Native}){
        Arena a;Engine e(a,backend);Batches b(e);LanePool lanes(4);
        e.add(p(a,"Job",{p(a,"A"),v(0)}),p(a,"Out",{p(a,"Nested",{v(0)})}));
        e.add(p(a,"Job",{v(0),v(1)}),p(a,"Other",{v(0),v(1)}));
        Id x=a.term("Job",{a.atom("A"),a.atom("P")}),y=a.term("Job",{a.atom("B"),a.atom("Q")}),z=a.atom("Unmatched");
        b.set("input",{x,y,x,z});b.apply("input","output",lanes);
        check(b.describe("output")=="output size=4 [Out(Nested(P)), Other(B, Q), Out(Nested(P)), Unmatched]"&&b.get("input")[0]==x,"batch ordered independent root rewriting and source preservation");
        check(b.executor.stats.unique==3&&b.executor.stats.matched==3&&b.get("output")[0]==b.get("output")[2],"batch deduplication preserves occurrence and match counts");
        if(backend==Backend::Native&&NativeProgram::supported())check(b.executor.stats.native_calls>0&&b.executor.stats.native_chunks==1,"batch executes generated native materialized group");
        Slots slots{e,{}};Frontier f(slots);f.collect(b.roots());
        check(a.show(b.get("output")[1])=="Other(B, Q)","batch roots survive Frontier collection");
        b.set("empty",{});b.apply("empty","empty",lanes);check(b.get("empty").empty(),"empty batch is valid");
        e.add(v(0),p(a,"Fallback",{v(0)}));b.apply("input","input",lanes);
        check(b.describe("input")=="input size=4 [Out(Nested(P)), Other(B, Q), Out(Nested(P)), Fallback(Unmatched)]","batch plan invalidates and preserves wildcard priority");
        b.drop("output");b.drop("empty");
    }
    {
        Arena a;Engine e(a,Backend::Native);Batches b(e);LanePool lanes(4);
        e.add(p(a,"Equal",{v(0),v(0)}),p(a,"Yes"));
        Id x=a.atom("Leaf"),y=x;
        for(size_t i=0;i<514;++i){x=a.term("U",{x});y=a.term("U",{y});}
        std::vector<Id> inputs;for(size_t i=0;i<8200;++i)inputs.push_back(a.term("Equal",{x,x}));
        inputs.push_back(a.term("Equal",{x,y}));b.set("src",std::move(inputs));b.set("dst",{a.atom("Old")});
        bool fault=false;try{b.apply("src","dst",lanes);}catch(const std::exception&){fault=true;}
        check(fault&&b.get("dst")[0]==a.atom("Old"),"batch fault in later block leaves destination unchanged");
    }
    {
        Arena a;Engine e(a,Backend::Native);BatchExecutor batch(e);LanePool lanes(4);
        for(size_t i=0;i<35;++i)e.add(p(a,"Job",{p(a,"K"+std::to_string(i)),v(0)}),p(a,"Out",{p(a,"Nested",{v(0)})}));
        e.add(p(a,"Identity",{v(0)}),v(0));
        auto key=a.atom("K34"),payload=a.atom("P");
        std::vector<Id> input;input.reserve(9000);
        for(size_t i=0;i<9000;++i)input.push_back(i%3==0?a.term("Identity",{payload}):a.term("Job",{key,payload}));
        auto result=batch.apply(input,lanes);
        bool correct=result.size()==input.size();
        for(size_t i=0;i<result.size();++i)correct&=i%3==0?result[i]==payload:a.show(result[i])=="Out(Nested(P))";
        check(correct&&batch.stats.tiles==36&&batch.stats.unique==9000&&batch.stats.matched==9000,"batch multi-block tiles preserve order and local handle isolation");
        if(NativeProgram::supported())check(batch.stats.native_chunks==4&&batch.stats.native_calls==21000,"batch native chunks and result-register capture");
        auto again=batch.apply(input,lanes);
        check(batch.stats.native_chunks==0&&a.equal(again.back(),result.back()),"batch compiled plans reused across calls");
    }
    {
        Arena a;Engine e(a,Backend::Compiled);LanePool lanes(2);BatchExecutor batch(e);
        e.add(v(0),p(a,"Wrapped",{v(0)}));
        std::vector<Id> roots;for(size_t i=0;i<200;++i)roots.push_back(a.atom("Shape"+std::to_string(i)));
        auto result=batch.apply(roots,lanes);
        bool valid=result.size()==roots.size();
        for(size_t i=0;i<result.size();++i)valid&=a.show(result[i])=="Wrapped(Shape"+std::to_string(i)+")";
        check(valid,"batch shape cache overflow falls back to ordered indexed matching");
    }
}
struct BatchBench {double time,setup;size_t unique,calls,checksum;};
BatchBench batch_trial(size_t n,size_t lanes_count,Backend backend,bool bulk,bool repeated){
    Arena a;Engine e(a,backend);BatchExecutor batch(e);LanePool lanes(lanes_count);
    // Same root shape and deep key tests. Distinct root handles in the
    // unique case (even when structurally equal) genuinely execute each item.
    for(size_t i=0;i<64;++i)e.add(p(a,"Cell",{p(a,"Key",{p(a,"K"+std::to_string(i))}),v(0)}),p(a,"Result"+std::to_string(i)));
    std::vector<Id> roots;roots.reserve(n);
    std::vector<Id> templates;
    for(size_t i=0;i<64;++i)templates.push_back(a.term("Cell",{a.term("Key",{a.atom("K"+std::to_string(i))}),a.atom("Payload")}));
    for(size_t i=0;i<n;++i){
        auto id=templates[(i*17)%64];
        if(!repeated){Node node=a.nodes[id];id=a.make_known(node.tag,node.args.data(),node.arity);}
        roots.push_back(id);
    }
    auto start=std::chrono::steady_clock::now();
    if(bulk)batch.apply(templates,lanes);else for(size_t warm=0;warm<Engine::HOT_THRESHOLD;++warm)for(auto root:templates)e.rewrite(root);
    auto ready=std::chrono::steady_clock::now();const auto base_calls=e.native_calls;
    std::vector<Id> output;
    if(bulk)output=batch.apply(roots,lanes);
    else{output.reserve(n);for(auto root:roots)output.push_back(e.rewrite(root).value_or(root));}
    auto finish=std::chrono::steady_clock::now();
    size_t checksum=0;
    for(size_t i=0;i<n;++i){
        size_t expected=(i*17)%64;
        if(a.show(output[i])!="Result"+std::to_string(expected))throw std::runtime_error("batch benchmark mismatch");
        checksum+=expected+1;
    }
    return {std::chrono::duration<double,std::milli>(finish-ready).count(),std::chrono::duration<double,std::milli>(ready-start).count(),bulk?batch.stats.unique:n,bulk?batch.stats.native_calls:e.native_calls-base_calls,checksum};
}
void batch_benchmark(size_t count){
    const size_t n=std::min<size_t>(count,100000);
    for(bool repeated:{false,true}){
        std::cout<<"\nBatch benchmark: "<<n<<" "<<(repeated?"repeated handles (64 unique)":"distinct handles")<<"; 64 ordered rules, 7 runs (ms)\n";
        struct Config{const char* label;size_t lanes;Backend backend;bool bulk;};
        for(auto config:{Config{"Scalar native",1,Backend::Native,false},Config{"Batch bytecode 1 lane",1,Backend::Compiled,true},Config{"Batch native 1 lane",1,Backend::Native,true},Config{"Batch native 2 lanes",2,Backend::Native,true},Config{"Batch native 4 lanes",4,Backend::Native,true}}){
            std::vector<double> times,setup;BatchBench last{};
            for(int i=0;i<7;++i){last=batch_trial(n,config.lanes,config.backend,config.bulk,repeated);times.push_back(last.time);setup.push_back(last.setup);}
            report_samples(config.label,times);std::sort(setup.begin(),setup.end());
            std::cout<<"    warmup median="<<setup[3]<<" ms; unique work="<<last.unique<<"; native calls="<<last.calls<<"; checksum="<<last.checksum<<'\n';
        }
    }
    // Cheap capture-only rules expose overhead when there is little work
    // for batching to amortize.
    std::cout<<"\nBatch benchmark: "<<n<<" distinct handles, single capture-only rule, 7 runs (ms)\n";
    for(auto config:{std::pair<const char*,size_t>{"Scalar native",0},{"Batch native 1 lane",1},{"Batch native 4 lanes",4}}){
        std::vector<double> samples;
        for(int r=0;r<7;++r){
            Arena a;Engine e(a);BatchExecutor batch(e);LanePool lanes(std::max<size_t>(1,config.second));
            e.add(p(a,"Identity",{v(0)}),v(0));Id payload=a.atom("Payload");
            std::vector<Id> roots;roots.reserve(n);
            for(size_t i=0;i<n;++i)roots.push_back(a.term("Identity",{payload}));
            if(config.second)batch.apply({roots.front()},lanes);else for(int i=0;i<64;++i)e.rewrite(roots.front());
            auto start=std::chrono::steady_clock::now();std::vector<Id> out;
            if(config.second)out=batch.apply(roots,lanes);
            else{out.reserve(n);for(auto root:roots)out.push_back(e.rewrite(root).value_or(root));}
            auto end=std::chrono::steady_clock::now();
            if(out.size()!=n||std::any_of(out.begin(),out.end(),[&](Id id){return id!=payload;}))throw std::runtime_error("cheap batch benchmark mismatch");
            samples.push_back(std::chrono::duration<double,std::milli>(end-start).count());
        }
        report_samples(config.first,samples);
    }
}
