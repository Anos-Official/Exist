#pragma once
void language_tests(){
    {
        std::istringstream source("program Demo {\n rules { A($x) =>\n B($x); C => D; }\n slot x = A(\n Z); repeat 2 { apply x; show x; }\n expect x == B(Z); }\n");
        SourceReader reader(source);auto code=reader.read();
        check(code.size()==8&&code[0].text=="rule A($x) =>  B($x)"&&code[1].text=="rule C => D"&&code[3].text=="apply x"&&code[5].text=="apply x"&&code.back().text=="expect x == B(Z)","structured EXA source expands rules, repeats and multiline expressions");
        check(code[0].line==2&&code[2].line==4&&code[3].line==5,"structured EXA retains physical source lines");
    }
    {
        std::istringstream source("data s = string \";{}#\" # comment\nrun A\n");
        SourceReader reader(source);auto code=reader.read();
        check(code.size()==2&&code.front().text=="data s = string \";{}#\"","quoted punctuation and comments remain literal");
    }
    for(const auto& input:{"program X { run A","repeat -2 { run A; }","repeat 100001 { run A; }","run A(B]","rules { repeat 2 { A => B; } }"}){
        bool rejected=false;try{std::istringstream source(input);SourceReader reader(source);reader.read();}catch(...){rejected=true;}
        check(rejected,"structured EXA rejects malformed or unbounded source");
    }
    {
        std::istringstream input("repeat 2 { route A is A { run A; } otherwise { run B; } until A is A within 1 { run C; } }");
        SourceReader reader(input);auto code=reader.read();using Op=SourceInstruction::Op;
        check(code.size()==14&&code[0].op==Op::Route&&code[0].jump==3&&code[2].jump==2&&code[4].op==Op::Until&&code[4].jump==3&&code[6].jump==-2&&code[7].jump==3&&code[13].jump==-2,"nested control flow uses relocatable jumps");
    }
    for(auto backend:{Backend::Native,Backend::Compiled,Backend::Interpreted,Backend::Adaptive}){
        Arena a;Engine e(a,backend);e.intrinsics=true;
        auto one=a.atom("I64.1"),zero=a.atom("I64.0"),yes=a.atom("B1.true");
        auto div=a.term("Compute",{a.atom("div"),one,zero});
        auto condition=a.term("Compute",{a.atom("ge"),one,zero});
        auto gate=a.term("Gate",{condition,one,div});
        auto step=e.step(gate);
        check(step&&a.show(*step)=="Gate(B1.true, I64.1, Compute(div, I64.1, I64.0))"&&e.normalize(gate)==one,"Gate reduces condition only and never executes rejected branch");
        bool error=false;try{e.normalize(a.term("Gate",{one,yes,div}));}catch(const std::runtime_error&){error=true;}
        check(error,"Gate rejects a non-Boolean normal form");
        e.add(p(a,"Gate",{v(0),v(1),v(2)}),p(a,"Override"));
        check(e.normalize(gate)==a.atom("Override"),"explicit rewrite takes priority over Gate intrinsic");
        Batches b(e);b.set("old",{one,zero});auto snap=b.snapshot("old");b.replace("old",0,yes);
        check(snap.get()[0]==one&&b.get("old")[0]==yes,"batch replacement preserves retained snapshot");
    }
    {
        Arena a;Engine e(a,Backend::Adaptive);Slots s{e,{}};Frontier f(s);Batches b(e);DataBank data;Modifiers m(s,f,b,data);f.workers(4);
        e.add(p(a,"Job",{v(0)}),p(a,"Done"));auto input=a.term("Job",{a.atom("X")});
        for(size_t i=0;i<4;++i){b.set("in",std::vector<Id>(50000,input));m.pipeline("in","out");}
        check(m.counts()==std::array<size_t,4>{4,4,4,4}&&b.get("out").size()==50000,"controller dynamically provisions multiple units of all four types");
        m.pipeline("in","out2");check(b.snapshot("out").shares(b.snapshot("out2"))&&m.stats().find("cached=1")!=std::string::npos,"automatic pipeline reuses allocation-free Banker result and Porter snapshot");
        m.store("saved",m.capture("batch","out"),256);
        m.store("saved2",m.capture("batch","out2"),256);
        m.maintenance(true);
        auto counts=m.counts();
        check(counts[0]==0&&counts[1]==1&&counts[2]==0&&counts[3]==0,"controller retires idle units and retains Banker storage");
        check(std::get<Batches::Snapshot>(m.load("saved2").value).get().size()==50000,"retired Banker migrates named storage without data loss");
        auto roots=m.roots();auto batchroots=b.roots();roots.insert(roots.end(),batchroots.begin(),batchroots.end());s.collect(roots);m.pipeline("in","out");check(b.get("out").front()==a.atom("Done"),"pipeline reprovisions units after retirement and collection");
        for(int i=0;i<20;++i)m.maintenance();
        check(m.counts()[0]==0&&m.counts()[2]==0&&m.counts()[3]==0,"automatic idle aging retires execution units");
    }
}
