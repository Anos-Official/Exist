#pragma once
#include "arm64_test.hpp"
void feature092_tests(){
    {
        Arena a;Engine e(a,Backend::Compiled);e.add(p(a,"Pair",{v(0),v(0)}),p(a,"Same",{v(0)}));e.add(p(a,"Pair",{v(0),v(1)}),p(a,"Other",{v(0),v(1)}));
        auto one=a.atom("A"),two=a.atom("B");std::array<Id,MAX_REGS> regs{};
        NativeContext ctx{&a,a.nodes.data(),regs.data(),{},{},{},{}};
        auto code=Arm64Emitter::emit_many({&e.code[0],&e.code[1]},false,false);
        regs[0]=a.term("Pair",{one,one});ctx.nodes=a.nodes.data();auto out=simulate_arm64(code,ctx);
        check(a.show(out)=="Same(A)","ARM64 emitted instructions simulate repeated-variable matching");
        regs[0]=a.term("Pair",{one,two});ctx.nodes=a.nodes.data();out=simulate_arm64(code,ctx);
        check(a.show(out)=="Other(A, B)","ARM64 emitted group miss preserves rule order");
        e.add(p(a,"World",{v(0),v(1)}),p(a,"World",{v(1),v(0)}));
        code=Arm64Emitter::emit_many({&e.code.back()},true,true);ctx.input[0]=one;ctx.input[1]=two;ctx.nodes=a.nodes.data();
        check(simulate_arm64(code,ctx)==0&&ctx.output[0]==two&&ctx.output[1]==one,"ARM64 projected group ABI simulated");
    }
    {
        Arena a;Engine e(a,Backend::Adaptive);e.intrinsics=true;
        auto x=a.atom("I64.-5"),y=a.atom("I64.7");auto out=e.normalize(a.term("Compute",{a.atom("add"),x,y}));
        check(a.nodes[out].arity==0&&a.show(out)=="I64.2"&&a.nodes[out].args[0]==2,"unboxed integer stores native bits without child node");
        auto f=e.normalize(a.term("Compute",{a.atom("mul"),a.atom("F64.2.5"),a.atom("F64.2")}));
        check(a.show(f)=="F64.5"&&a.nodes[f].arity==0,"unboxed float arithmetic");
        check(a.atom("I64.0002")==out,"unboxed scalar literal canonicalization");
    }
    {
        Arena a;Engine e(a,Backend::Compiled);e.record_traces=true;
        e.add(p(a,"Start",{v(0)}),p(a,"Branch",{v(0)}));
        e.add(p(a,"Branch",{p(a,"A")}),p(a,"Mid"));e.add(p(a,"Branch",{v(0)}),p(a,"Other"));e.add(p(a,"Mid"),p(a,"Done"));
        auto root=a.term("Start",{a.atom("A")});
        for(size_t i=0;i<4;++i)if(a.show(e.normalize(root))!="Done")throw std::runtime_error("observed trace");
        check(e.observed_hits>0&&a.show(e.normalize(a.term("Start",{a.atom("B")})))=="Other","observed trace exact guard protects data-dependent branch");
    }
    {
        Arena a;Engine e(a,Backend::Compiled);LanePool lanes(4);
        e.add(p(a,"A",{v(0)}),p(a,"B",{p(a,"Tmp",{v(0)})}));
        e.add(p(a,"B",{p(a,"Tmp",{v(0)})}),p(a,"C",{v(0)}));
        auto input=a.term("A",{a.atom("X")});size_t before=a.live();
        FusedBatch fused(e);fused.plan({input,input},2,lanes);auto result=fused.results();
        check(result[0]==result[1]&&a.show(result[0])=="C(X)"&&a.live()==before+1,"fused batch removes intermediate global allocations");
    }
    {
        Arena a;Engine e(a,Backend::Compiled);Slots slots{e,{}};StateBank bank(slots);Searches search(e,bank);LanePool lanes(4);
        auto hit=a.term("Hit",{a.atom("A")}),root=a.term("Tree",{a.term("No",{a.atom("X")}),hit});
        search.start("d",root,p(a,"Hit",{v(0)}),Searches::Order::DFS,false,false,32);
        check(search.pump("d",100,&lanes).find("Hit(A)")!=std::string::npos&&search.sessions.at("d").parallel_waves,"parallel DFS preserves ordered hit");
        search.rebase("d",root);search.pump("d",100,&lanes);check(search.sessions.at("d").reused>0,"incremental search reuses memoized immutable nodes");
        e.add(p(a,"Check",{p(a,"Hit",{p(a,"A")})}),p(a,"True"));
        search.start("c",root,v(0),Searches::Order::BFS,false,false,32,{},true);
        check(search.pump("c",100,&lanes).find("Hit(A)")!=std::string::npos,"constraint search checks generated predicate");
    }
    {
        Arena a;Engine e(a,Backend::Native);Slots s{e,{}};Frontier f(s);f.workers(4);f.speculative=true;
        e.add(p(a,"ResumeTxn",{p(a,"Work"),v(0)}),p(a,"CommitTxn",{p(a,"Done",{p(a,"OK")}),v(0)}));
        for(size_t i=0;i<4;++i)s.set("s"+std::to_string(i),a.atom("A"));
        for(size_t i=0;i<8;++i)f.spawn("t"+std::to_string(i),a.atom("Work"),{"s0","s1","s2","s3"},true,true);
        f.pump(8);check(f.stats.parallel_turns==8&&f.stats.commits==8,"parallel wide transaction projection and publication");
    }
    {
        Arena a;Engine e(a);Slots s{e,{}};Systems sys(s);sys.register_adapter("reverse",exa_reverse_buffer);AsyncHost host(sys,{});
        ReplayTape tape;tape.start();auto clock=tape.clock();
        if(tape.submit("job",{1,2,3}))host.adapter("job","reverse",{1,2,3});
        auto value=tape.poll("wait",host,"job",true);tape.verify("pump","2:3:1");
        auto image=tape.save();tape.load(image);
        check(tape.clock()==clock&&!tape.submit("job",{1,2,3})&&tape.poll("wait",host,"job",true)==value,"tape replays host observations without resubmission");
        tape.verify("pump","2:3:1");check(tape.complete(),"tape verifies logical timer event order");
        DataBank data;data.set("x",DataBank::Buffer(100,0));auto n=data.bytes();data.limit(n);
        data.copy("x","alias");bool denied=false;try{data.set("y",DataBank::Buffer(1,0));}catch(...){denied=true;}
        check(denied&&data.bytes()==n,"payload budget counts shared values once");
        auto wav=wav_pcm16({0,0,255,127},8000,1);auto ppm=ppm_rgb({255,0,0},1,1);
        check(wav.size()==48&&wav[0]=='R'&&ppm.back()==0,"concrete WAV and RGB frame encoders");
        auto shader=gpu_rules(e);check(std::string(shader.begin(),shader.end()).find("STRIDE")!=std::string::npos,"GPU structural shader generation");
    }
}
