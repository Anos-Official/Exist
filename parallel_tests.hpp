#pragma once
void parallel_tests(){
    {
        Arena a;Engine e(a);Slots s{e,{}};Frontier f(s);f.workers(4);
        for(size_t i=0;i<40;++i)e.add(p(a,"Resume",{p(a,"J"+std::to_string(i)),v(0)}),p(a,"Commit",{p(a,"Done",{p(a,"Out",{v(0)})}),p(a,"Box",{p(a,"Inner",{v(0)})})}));
        for(size_t i=0;i<4;++i){auto name="S"+std::to_string(i);s.set(name,a.atom("Z"));f.spawn("T"+std::to_string(i),a.atom("J39"),{name},true);}
        f.pump(4);
        check(f.stats.waves==1&&a.show(s.get("S3"))=="Box(Inner(Z))"&&a.show(f.tasks[3].continuation)=="Out(Z)","native Strand chunks preserve nested private allocations and source order");
        if(NativeProgram::supported()){
            check(f.pool().compiled_chunks==3&&f.pool().compile_jobs==3&&f.pool().native_calls==12,"parallel native compilation emits and executes multiple priority chunks");
        }
        f.collect();
        e.add(p(a,"Resume",{p(a,"Fresh")}),p(a,"Commit",{p(a,"Done",{p(a,"Yes")})}));
        for(size_t i=0;i<4;++i)f.spawn("Fresh"+std::to_string(i),a.atom("Fresh"),{},true);
        f.pump(4);
        check(a.show(f.tasks.back().continuation)=="Yes"&&(!NativeProgram::supported()||f.pool().compile_batches==2),"native Strand code invalidates after rule registration and GC");
    }
    {
        Arena a;Engine e(a,Backend::Compiled);Slots s{e,{}};Frontier f(s);f.workers(2);
        e.add(p(a,"Resume",{p(a,"Job")}),p(a,"Commit",{p(a,"Done",{p(a,"Ok")})}));
        for(size_t i=0;i<100;++i)f.spawn("T"+std::to_string(i),a.atom("Job"),{},true);
        f.pump(100);
        check(f.stats.commits==100&&f.stats.waves==4&&f.stats.max_width==32,"wide Strand batches amortize handoffs without exceeding pump budget");
    }
    {
        Arena a;Engine e(a,Backend::Compiled);LanePool lanes(4);Depth serial(e),parallel(e,&lanes);
        Id leaf=a.atom("Dead");
        for(int i=0;i<4;++i)leaf=a.term("Fork",{leaf,leaf,leaf});
        auto hit=a.term("Hit",{a.atom("X"),a.atom("X")});
        auto tree=a.term("Root",{leaf,hit,hit,leaf});
        auto goal=p(a,"Hit",{v(0),v(0)});
        bool same=true;
        for(size_t budget:{0u,1u,31u,32u,50u,121u,122u,123u,200u,1000u})for(size_t level:{0u,1u,2u,4u,10u}){
            auto x=serial.serial_search(tree,goal,false,budget,level),y=parallel.search(tree,goal,false,budget,level);
            same&=x.state==y.state&&x.visits==y.visits&&x.path==y.path&&x.value==y.value;
        }
        check(same&&parallel.parallel_branches==4,"parallel Depth preserves exact DFS order, visit budget and level limits");
        auto z=parallel.search(tree,goal,false,1000);
        check(z.path==std::vector<size_t>{1}&&z.visits==123,"parallel Depth earliest branch wins");
        Slots slots{e,{}};slots.set("tree",tree);parallel.edit(slots,"tree",goal,p(a,"Fixed",{v(0)}),1000);
        check(a.nodes[slots.get("tree")].args[2]==hit&&a.nodes[slots.get("tree")].args[1]!=hit,"parallel Depth edit publishes only earliest matching occurrence");
        e.add(p(a,"Expand",{p(a,"Start")}),p(a,"Branch",{p(a,"Loop"),p(a,"Next"),p(a,"Malformed")}));
        e.add(p(a,"Expand",{p(a,"Loop")}),p(a,"Branch",{p(a,"Loop")}));
        e.add(p(a,"Expand",{p(a,"Next")}),p(a,"Branch",{p(a,"Target",{p(a,"Nested",{p(a,"Data")})})}));
        e.add(p(a,"Expand",{p(a,"Malformed")}),p(a,"Bad"));
        auto start=a.atom("Start");auto target=p(a,"Target",{v(0)});
        auto x=serial.serial_search(start,target,true,100,10),y=parallel.search(start,target,true,100,10);
        check(x.state==y.state&&x.path==y.path&&x.visits==y.visits&&a.equal(x.value,y.value)&&a.show(y.bindings[0])=="Nested(Data)","parallel generative Depth materializes winner and ignores later malformed branch");
        auto missing=p(a,"NotFound");bool fault=false;
        try{parallel.search(start,missing,true,100,4);}catch(const std::exception&){fault=true;}
        check(fault,"parallel Depth propagates errors in logically visited branches");
        auto budgeted=parallel.search(start,target,true,32,100);
        check(budgeted.state==DepthState::Budget&&budgeted.visits==32,"parallel Depth cannot spend speculative later branch budget");
        auto unary=a.term("Unary",{tree});
        check(parallel.search(unary,goal,false,1000).path==std::vector<size_t>({0,1}),"parallel Depth splits after unary prefix");
    }
}
struct ParallelBench {double setup,ms;uint64_t checksum,calls;};
ParallelBench native_strand_trial(size_t workers,Backend backend,size_t n){
    Arena a;Engine e(a,backend);Slots s{e,{}};Frontier f(s);f.workers(workers);
    for(size_t i=0;i<128;++i)e.add(p(a,"Resume",{p(a,"Job",{p(a,"Key"+std::to_string(i)),v(0)})}),p(a,"Commit",{p(a,"Done",{p(a,"Result",{v(0)})})}));
    auto job=a.term("Job",{a.atom("Key127"),a.atom("Payload")});
    for(size_t i=0;i<n;++i)f.spawn("T"+std::to_string(i),job,{},true);
    auto& pool=f.pool();auto start=std::chrono::steady_clock::now();pool.prepare();auto ready=std::chrono::steady_clock::now();
    // Directly exercise the same compiled plans, without timing task allocation.
    f.pump(n);auto end=std::chrono::steady_clock::now();
    uint64_t sum=0;for(size_t i=0;i<n;++i)if(f.tasks[i].state==TaskState::Done&&a.show(f.tasks[i].continuation)=="Result(Payload)")sum+=i+1;
    if(sum!=n*(n+1)/2)throw std::runtime_error("native Strand benchmark mismatch");
    return {std::chrono::duration<double,std::milli>(ready-start).count(),std::chrono::duration<double,std::milli>(end-ready).count(),sum,pool.native_calls};
}
double native_large_generation(size_t workers){
    Arena a;Engine e(a);Slots slots{e,{}};Frontier f(slots);f.workers(workers);
    for(size_t count=1;count<=4;++count)for(size_t i=0;i<512;++i){
        Expr pattern=v(0),replacement=v(0);
        for(size_t j=0;j<6;++j){
            pattern=p(a,"Layer",{p(a,"K"+std::to_string(i)),pattern});
            replacement=p(a,"Value",{replacement,p(a,"L"+std::to_string(j))});
        }
        Expr before=p(a,"Resume",{pattern}),after=p(a,"Commit",{p(a,"Done",{replacement})});
        for(size_t j=1;j<count;++j){before.args.push_back(v(static_cast<int>(j)));after.args.push_back(v(static_cast<int>(j)));}
        e.add(std::move(before),std::move(after));
    }
    auto& pool=f.pool();auto start=std::chrono::steady_clock::now();pool.prepare();auto end=std::chrono::steady_clock::now();
    if(pool.compiled_chunks!=128)throw std::runtime_error("large compilation benchmark incomplete");
    return std::chrono::duration<double,std::milli>(end-start).count();
}
void parallel_benchmark(size_t count){
    size_t n=std::min<size_t>(count,4096);
    std::cout<<"\nNative Strand benchmark: "<<n<<" tasks, 128 ordered rules, 7 runs (ms); generation separate from execution\n";
    for(auto mode:{Backend::Compiled,Backend::Native}){
        for(size_t workers:{2u,4u}){
            std::vector<double> setup,times;ParallelBench last{};
            for(int r=0;r<7;++r){last=native_strand_trial(workers,mode,n);setup.push_back(last.setup);times.push_back(last.ms);}
            std::string label=std::string(mode==Backend::Native?"Native":"Bytecode")+" "+std::to_string(workers)+" lanes";
            report_samples(label.c_str(),times);std::sort(setup.begin(),setup.end());
            std::cout<<"    generation median="<<setup[3]<<" ms; native calls="<<last.calls<<"; checksum="<<last.checksum<<'\n';
        }
    }
    if(NativeProgram::supported()){
        std::cout<<"Native rule generation only: 128 rules, 7 runs (ms)\n";
        for(size_t workers:{1u,2u,4u}){
            std::vector<double> samples;
            for(int r=0;r<7;++r)samples.push_back(native_strand_trial(workers,Backend::Native,1).setup);
            report_samples((std::to_string(workers)+" lane(s)").c_str(),samples);
        }
    }
    if(NativeProgram::supported()){
        std::cout<<"Native rule generation only: 2048 deeper rules, 7 runs (ms)\n";
        for(size_t workers:{1u,2u,4u}){
            std::vector<double> samples;for(int r=0;r<7;++r)samples.push_back(native_large_generation(workers));
            report_samples((std::to_string(workers)+" lane(s)").c_str(),samples);
        }
    }
    Arena a;Engine e(a,Backend::Compiled);Id subtree=a.atom("Dead");
    for(int i=0;i<8;++i)subtree=a.term("Tree",{subtree,subtree,subtree,subtree});
    Id root=a.term("Root",{subtree,subtree,subtree,subtree});auto goal=p(a,"Target");
    std::cout<<"\nParallel Depth benchmark: absent goal, 349525 structural occurrences, 7 runs (ms), pool warmed\n";
    for(size_t workers:{1u,2u,4u}){
        LanePool lanes(workers);Depth depth(e,&lanes);std::vector<double> samples;DepthResult result;
        for(int r=0;r<7;++r){auto start=std::chrono::steady_clock::now();result=depth.search(root,goal,false,1000000);auto end=std::chrono::steady_clock::now();
            samples.push_back(std::chrono::duration<double,std::milli>(end-start).count());if(result.state!=DepthState::Exhausted||result.visits!=349525)throw std::runtime_error("Depth benchmark mismatch");}
        report_samples((std::to_string(workers)+" lane(s)").c_str(),samples);
        std::cout<<"    logical visits="<<result.visits<<"; parallel branches="<<depth.parallel_branches<<"; speculative visits="<<depth.speculative_visits<<'\n';
    }
    std::cout<<"\nGenerative Depth benchmark: absent goal, 21845 generated states, 7 runs (ms), pool warmed\n";
    for(size_t workers:{1u,2u,4u}){
        LanePool lanes(workers);std::vector<double> samples;
        for(int r=0;r<7;++r){
            Arena ga;Engine ge(ga,Backend::Compiled);Depth depth(ge,&lanes);
            auto P=[&](const std::string& name,std::initializer_list<Expr> children={}){return p(ga,name,children);};
            ge.add(P("Expand",{P("State",{P("S",{v(0)}),v(1)})}),P("Branch",{
                P("State",{v(0),P("A",{v(1)})}),P("State",{v(0),P("B",{v(1)})}),
                P("State",{v(0),P("C",{v(1)})}),P("State",{v(0),P("D",{v(1)})})}));
            ge.add(P("Expand",{P("State",{P("Z"),v(0)})}),P("Branch"));
            Id levels=ga.atom("Z");for(int i=0;i<7;++i)levels=ga.term("S",{levels});
            Id start=ga.term("State",{levels,ga.atom("Path")});auto goal=P("Target");
            auto begin=std::chrono::steady_clock::now();auto result=depth.search(start,goal,true,1000000);auto end=std::chrono::steady_clock::now();
            if(result.state!=DepthState::Exhausted||result.visits!=21845)throw std::runtime_error("generative Depth benchmark mismatch");
            samples.push_back(std::chrono::duration<double,std::milli>(end-begin).count());
        }
        report_samples((std::to_string(workers)+" lane(s)").c_str(),samples);
    }
}
