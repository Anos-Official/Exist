#pragma once
void perf10_tests(){
    {
        Arena a;auto atom=a.atom("Leaf");Id x=atom,y=atom;
        for(unsigned i=0;i<40;++i){x=a.term("Pair",{x,x});y=a.term("Pair",{y,y});}
        check(a.equal(x,y),"DAG equality shares exact repeated comparisons at depth 40");
        auto different=a.term("Pair",{y,a.atom("Other")});
        check(!a.equal(x,different),"DAG equality still rejects differing branches");
        Id u=x,vv=y;
        for(unsigned i=0;i<474;++i){u=a.term("U",{u});vv=a.term("U",{vv});}
        bool exhausted=false;try{a.equal(u,vv);}catch(const std::runtime_error&){exhausted=true;}
        check(exhausted,"DAG memo retains equality depth exhaustion");
        a.collect({x,y});auto first=a.term("New",{atom});auto second=a.term("New",{a.atom("Other")});
        check(!a.equal(first,second)&&a.equal(x,y),"DAG memo cannot survive collection with stale identities");
    }
    {
        Arena a;Engine e(a,Backend::Adaptive);auto x=a.atom("X");
        for(auto name:{"A","B","C"})e.add(p(a,"Root",{p(a,name)}),p(a,"Result"+std::string(name)));
        auto b_atom=a.atom("B");auto root=a.term("Root",{a.atom("A")});
        check(e.rewrite(root)==a.atom("ResultA")&&e.rewrite(root)==a.atom("ResultA"),"exact direct cache repeats proven result");
        a.collect({});auto reused=a.term("Root",{b_atom});
        check(reused==root&&e.rewrite(reused)==a.atom("ResultB"),"exact direct cache invalidates on recycled handle");
        e.add(v(0),p(a,"Fallback"));
        check(e.rewrite(a.atom("X"))==a.atom("Fallback")&&a.valid(x),"exact direct cache invalidates on registration");
    }
    for(auto backend:{Backend::Compiled,Backend::Native,Backend::Adaptive}){
        Arena a;Engine e(a,backend);LanePool lanes(4);BatchExecutor batch(e);
        e.add(p(a,"Job",{p(a,"Special",{v(0)}),v(1)}),p(a,"Early"));
        for(unsigned i=0;i<32;++i)e.add(p(a,"Job",{p(a,"Key",{p(a,"K"+std::to_string(i))}),v(0)}),p(a,"R"+std::to_string(i)));
        e.add(p(a,"Job",{v(0),v(1)}),p(a,"Default"));
        std::vector<Id> roots;
        for(unsigned i=0;i<32;++i){
            roots.push_back(a.term("Job",{a.term("Key",{a.atom("K"+std::to_string(i))}),a.atom("P")}));
            roots.push_back(a.term("Job",{a.term("Special",{a.atom("K"+std::to_string(i))}),a.atom("P")}));
            roots.push_back(a.term("Job",{a.term("Other",{a.atom("K"+std::to_string(i))}),a.atom("P")}));
        }
        roots.push_back(a.term("Job",{a.atom("Missing"),a.atom("P")}));
        auto out=batch.apply(roots,lanes);bool same=true;
        for(size_t i=0;i<roots.size();++i){auto expected=e.rewrite_interpreted(roots[i]);same&=expected==e.rewrite(roots[i])&&expected==out[i];}
        check(same,"deep rule discrimination preserves priority, intermediate guards and batch equivalence");
        e.add(p(a,"Added"),p(a,"New"));out=batch.apply(roots,lanes);
        check(out.front()==a.atom("R0")&&out.back()==a.atom("Default"),"deep path plans invalidate safely after registration");
    }
}
