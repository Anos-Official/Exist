#pragma once
void adaptive_tests(){
    {
        LanePool lanes(8);
        for(size_t width:{1u,2u,4u,8u,2u,1u,8u,4u}){
            std::array<std::atomic<unsigned>,37> hits;for(auto& h:hits)h.store(0);
            lanes.run(hits.size(),[&](size_t i){++hits[i];},width);
            for(auto& h:hits)if(h!=1)throw std::runtime_error("lane subset mismatch");
        }
        check(true,"adaptive lane subsets execute each job exactly once");
    }
    {
        AdaptivePolicy p;auto& profile=p.profile(Family::Batch,77);profile.calls=4;
        profile.cost[static_cast<size_t>(Strategy::Bytecode)]={20,4};
        profile.cost[static_cast<size_t>(Strategy::N4)]={10,4};
        auto allowed=strategy_bit(Strategy::Bytecode)|strategy_bit(Strategy::N4);
        auto d=p.choose(Family::Batch,77,allowed,Strategy::Bytecode);
        check(d.mode==Strategy::N4,"adaptive policy exploits measured cheapest permitted strategy");
        auto restricted=p.choose(Family::Batch,77,strategy_bit(Strategy::Bytecode),Strategy::Bytecode);
        check(restricted.mode==Strategy::Bytecode,"adaptive policy respects updated execution constraints");
        p.invalidate();check(p.profile(Family::Batch,77).calls==0,"adaptive profiles invalidate on rule changes");
    }
    {
        Arena a;Engine e(a,Backend::Adaptive);
        e.add(p(a,"Identity",{v(0)}),v(0));
        auto value=a.atom("Value"),root=a.term("Identity",{value});
        check(e.rewrite(root)==value&&e.policy().counts[0][static_cast<size_t>(Strategy::Direct)]==1,"adaptive scalar proves capture result without executing rule");
        e.add(p(a,"Cold",{p(a,"A")}),p(a,"B"));
        auto cold=a.term("Cold",{a.atom("A")});
        for(int i=0;i<3;++i)check(e.rewrite(cold)==a.atom("B"),"adaptive cold scalar agrees");
        check(e.policy().counts[0][static_cast<size_t>(Strategy::Interpret)]==2&&e.policy().counts[0][static_cast<size_t>(Strategy::Bytecode)]>=1,"adaptive cold interpretation promotes to bytecode");
        for(size_t i=0;i<16;++i)e.add(p(a,"Job",{p(a,"K"+std::to_string(i)),v(0)}),p(a,"Result",{v(0)}));
        auto job=a.term("Job",{a.atom("K15"),value});
        bool correct=true;for(size_t i=0;i<80;++i)correct&=a.show(*e.rewrite(job))=="Result(Value)";
        check(correct,"adaptive hot scalar preserves ordered structural results");
        if(NativeProgram::supported())check(e.native_calls>0&&e.policy().counts[0][static_cast<size_t>(Strategy::Native)]>0,"adaptive hot scalar promotes to generated code");
        e.add(p(a,"Start"),p(a,"Mid"));e.add(p(a,"Mid"),p(a,"End"));
        auto start=a.atom("Start");
        check(e.normalize(start)==a.atom("End")&&e.policy().counts[static_cast<size_t>(Family::Normalize)][static_cast<size_t>(Strategy::Fusion)]==1,"adaptive normalization selects safe fusion");
        bool failed=false;try{e.normalize(start,2);}catch(const std::exception&){failed=true;}
        check(failed,"adaptive fusion keeps logical step budget");
    }
    {
        Arena a;Engine e(a,Backend::Adaptive);Slots s{e,{}};Frontier f(s);f.workers(4);
        e.add(p(a,"Resume",{p(a,"Cheap")}),p(a,"Commit",{p(a,"Done",{p(a,"Ok")})}));
        f.spawn("a",a.atom("Cheap"),{},true);f.spawn("b",a.atom("Cheap"),{},true);f.pump(2);
        check(f.stats.waves==0&&f.tick==2&&f.stats.commits==2,"adaptive Strand avoids tiny synchronization barrier");
        e.add(p(a,"Resume",{p(a,"Equal",{v(0),v(0)})}),p(a,"Commit",{p(a,"Done",{p(a,"Yes")})}));
        Id x=a.atom("L"),y=x;for(int i=0;i<9;++i){x=a.term("Pair",{x,x});y=a.term("Pair",{y,y});}
        auto task=a.term("Equal",{x,y});
        for(int i=0;i<64;++i)f.spawn("T"+std::to_string(i),task,{},true);
        f.pump(64);
        check(f.stats.waves==1&&f.stats.commits==66&&f.tick==66&&f.tasks.back().continuation==a.atom("Yes"),"adaptive Strand parallelizes costly independent FIFO turns");
        check(e.policy().observations>0,"adaptive Strand records actual execution cost");
    }
    {
        Arena a;Engine e(a,Backend::Adaptive);LanePool lanes(4);Depth depth(e,&lanes);
        auto goal=p(a,"Missing");Id small_tree=a.term("Tree",{a.atom("A"),a.atom("B")});
        auto r=depth.search(small_tree,goal,false,1000);
        check(r.visits==3&&depth.parallel_branches==0,"adaptive Depth avoids parallelism for small tree");
        Id large=a.atom("Dead");for(int i=0;i<5;++i)large=a.term("Tree",{large,large,large,large});
        bool same=true;for(int i=0;i<8;++i){auto result=depth.search(large,goal,false,10000);same&=result.state==DepthState::Exhausted&&result.visits==1365;}
        auto& stats=e.policy().counts[static_cast<size_t>(Family::Depth)];
        check(same&&stats[static_cast<size_t>(Strategy::Serial)]>0&&stats[static_cast<size_t>(Strategy::BC4)]>0&&e.policy().explorations>0,"adaptive Depth learns serial and parallel costs without changing visits");
    }
    {
        Arena a;Engine e(a,Backend::Adaptive);BatchExecutor batch(e);LanePool lanes(4);
        for(size_t i=0;i<32;++i)e.add(p(a,"Cell",{p(a,"K"+std::to_string(i)),v(0)}),p(a,"Result",{v(0)}));
        auto payload=a.atom("Data"),key=a.atom("K31"),root=a.term("Cell",{key,payload});
        auto repeated=batch.apply(std::vector<Id>(10000,root),lanes);
        check(batch.stats.unique==1&&batch.stats.native_calls==0&&a.show(repeated.back())=="Result(Data)","adaptive batch chooses after exact-handle deduplication");
        std::vector<Id> roots;for(size_t i=0;i<4096;++i)roots.push_back(a.term("Cell",{key,payload}));
        bool same=true;for(int i=0;i<12;++i){
            auto result=batch.apply(roots,lanes);same&=result.size()==roots.size()&&a.show(result.back())=="Result(Data)"&&batch.stats.matched==roots.size();
        }
        check(same&&e.policy().observations>=12&&e.policy().explorations>0,"adaptive batch explores real executions and preserves outputs");
        if(NativeProgram::supported()){
            auto& stats=e.policy().counts[static_cast<size_t>(Family::Batch)];
            check(stats[static_cast<size_t>(Strategy::N4)]>0,"adaptive batch selects native parallel execution");
        }
        e.add(p(a,"Fresh"),p(a,"Done"));
        auto result=batch.apply({a.atom("Fresh")},lanes);
        check(result[0]==a.atom("Done")&&e.policy().invalidations>0,"adaptive batch observes new rules and invalidates policy");
    }
}
void adaptive_benchmark(size_t count){
    const size_t n=std::min<size_t>(count,100000);
    std::cout<<"\nAdaptive batch benchmark: "<<n<<" distinct handles; 64 rules, 16 learning rounds + 7 timed rounds (ms)\n";
    for(auto backend:{Backend::Native,Backend::Adaptive}){
        Arena a;Engine e(a,backend);BatchExecutor batch(e);LanePool lanes(4);
        for(size_t i=0;i<64;++i)e.add(p(a,"Cell",{p(a,"Key",{p(a,"K"+std::to_string(i))}),v(0)}),p(a,"Result"+std::to_string(i)));
        std::vector<Id> templates,roots;roots.reserve(n);
        for(size_t i=0;i<64;++i)templates.push_back(a.term("Key",{a.atom("K"+std::to_string(i))}));
        auto value=a.atom("Payload");
        for(size_t i=0;i<n;++i)roots.push_back(a.term("Cell",{templates[(i*17)%64],value}));
        std::vector<double> timings;
        for(int r=0;r<23;++r){
            auto begin=std::chrono::steady_clock::now();auto out=batch.apply(roots,lanes);auto end=std::chrono::steady_clock::now();
            if(r>=16)timings.push_back(std::chrono::duration<double,std::milli>(end-begin).count());
            for(size_t i=0;i<n;++i)if(a.show(out[i])!="Result"+std::to_string((i*17)%64))throw std::runtime_error("adaptive benchmark mismatch");
        }
        report_samples(backend==Backend::Native?"Forced native 4 lanes":"Adaptive",timings);
        if(e.automatic())std::cout<<e.policy().summary()<<'\n';
    }
    std::cout<<"\nAdaptive light batch: "<<n<<" distinct capture-only inputs; 16 learning + 7 timed rounds (ms)\n";
    for(auto backend:{Backend::Native,Backend::Adaptive}){
        Arena a;Engine e(a,backend);BatchExecutor batch(e);LanePool lanes(4);
        e.add(p(a,"Identity",{v(0)}),v(0));auto value=a.atom("Payload");
        std::vector<Id> roots;roots.reserve(n);for(size_t i=0;i<n;++i)roots.push_back(a.term("Identity",{value}));
        std::vector<double> timings;
        for(int r=0;r<23;++r){
            auto begin=std::chrono::steady_clock::now();auto out=batch.apply(roots,lanes);auto end=std::chrono::steady_clock::now();
            if(r>=16)timings.push_back(std::chrono::duration<double,std::milli>(end-begin).count());
            if(out.size()!=n||std::any_of(out.begin(),out.end(),[&](Id id){return id!=value;}))throw std::runtime_error("adaptive light mismatch");
        }
        report_samples(backend==Backend::Native?"Forced native 4 lanes":"Adaptive",timings);
        if(e.automatic())std::cout<<e.policy().summary()<<'\n';
    }
    std::cout<<"\nAdaptive Strand: 512 two-item cheap waves, 7 runs (ms)\n";
    for(auto backend:{Backend::Native,Backend::Adaptive}){
        std::vector<double> samples;size_t waves=0;
        for(int r=0;r<7;++r){
            Arena a;Engine e(a,backend);Slots slots{e,{}};Frontier f(slots);f.workers(4);
            e.add(p(a,"Resume",{p(a,"Work")}),p(a,"Commit",{p(a,"Done",{p(a,"Ok")})}));
            auto root=a.atom("Work");for(size_t i=0;i<1024;++i)f.spawn("T"+std::to_string(i),root,{},true);
            f.pool();auto begin=std::chrono::steady_clock::now();
            for(int j=0;j<512;++j)f.pump(2);
            auto end=std::chrono::steady_clock::now();waves=f.stats.waves;
            if(f.stats.commits!=1024||f.tick!=1024)throw std::runtime_error("adaptive strand benchmark mismatch");
            samples.push_back(std::chrono::duration<double,std::milli>(end-begin).count());
        }
        report_samples(backend==Backend::Native?"Forced native 4 lanes":"Adaptive",samples);
        std::cout<<"    parallel barriers="<<waves<<'\n';
    }
    std::cout<<"\nAdaptive Depth: 512 small searches (3 visits each), 7 runs (ms)\n";
    for(auto backend:{Backend::Native,Backend::Adaptive}){
        Arena a;Engine e(a,backend);LanePool lanes(4);Depth depth(e,&lanes);
        auto root=a.term("Tree",{a.atom("A"),a.atom("B")});auto goal=p(a,"Missing");
        std::vector<double> samples;size_t splits=0;
        for(int r=0;r<7;++r){
            auto begin=std::chrono::steady_clock::now();splits=0;
            for(int j=0;j<512;++j){auto result=depth.search(root,goal,false,1000);
                if(result.visits!=3||result.state!=DepthState::Exhausted)throw std::runtime_error("adaptive Depth benchmark mismatch");
                splits+=depth.parallel_branches!=0;
            }
            auto end=std::chrono::steady_clock::now();samples.push_back(std::chrono::duration<double,std::milli>(end-begin).count());
        }
        report_samples(backend==Backend::Native?"Forced native 4 lanes":"Adaptive",samples);
        std::cout<<"    parallel splits="<<splits<<'\n';
    }
    std::cout<<"\nAdaptive scalar: "<<n<<" capture-only rewrites, 7 runs (ms)\n";
    for(auto backend:{Backend::Native,Backend::Adaptive}){
        Arena a;Engine e(a,backend);e.add(p(a,"Identity",{v(0)}),v(0));
        auto value=a.atom("Value"),root=a.term("Identity",{value});
        for(int i=0;i<128;++i)e.rewrite(root);
        std::vector<double> samples;
        for(int r=0;r<7;++r){
            auto begin=std::chrono::steady_clock::now();size_t checksum=0;
            for(size_t i=0;i<n;++i)checksum+=e.rewrite(root).value_or(NONE)==value;
            auto end=std::chrono::steady_clock::now();if(checksum!=n)throw std::runtime_error("adaptive scalar benchmark mismatch");
            samples.push_back(std::chrono::duration<double,std::milli>(end-begin).count());
        }
        report_samples(backend==Backend::Native?"Forced native":"Adaptive",samples);
    }
}
