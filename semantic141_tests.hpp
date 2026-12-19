#pragma once
void semantic141_tests(){
    for(auto backend:{Backend::Native,Backend::Compiled,Backend::Interpreted,Backend::Adaptive}){
        Arena a;Engine e(a,backend);e.add(p(a,"A"),p(a,"B"));auto x=a.atom("A"),y=a.atom("B");
        check(e.normalize(x,1)==y&&e.normalize(y,0)==y,"exact successful-rewrite budget including zero normal form");
        bool rejected=false;try{e.normalize(x,0);}catch(...){rejected=true;}
        check(rejected,"zero budget rejects reducible term");
        Slots s{e,{}};s.set("x",x);rejected=false;
        try{s.set("x",e.normalize(x,0));}catch(...){rejected=true;}
        check(rejected&&s.get("x")==x,"failed resolution leaves destination unchanged");
        Journal journal(e);journal.record("a",x,2);e.intrinsics=true;rejected=false;
        try{journal.replay("a");}catch(...){rejected=true;}
        check(rejected,"journal rejects incompatible intrinsic mode");
    }
    {
        DataBank d;LanePool lanes(2);
        d.float_fill("x",1,2,1.5);d.copy("x","snapshot");d.float_put("x",0,0,2.5);
        check(d.as<FloatField>("snapshot").cells[0]==1.5&&d.as<FloatField>("x").cells[0]==2.5,"float update preserves snapshot");
        d.float_fill("huge",1,1,1e308);d.float_fill("dest",1,1,42);bool error=false;
        try{d.float_transform("huge","huge","dest","floatmatmul",lanes);}catch(...){error=true;}
        check(error&&d.as<FloatField>("dest").cells[0]==42,"nonfinite float matrix result leaves destination unchanged");
        d.set("tiny",1e-10);check(parse_float(d.describe("tiny"))==1e-10,"float description round trips small values");
        d.set("one",int64_t(1));d.set("two",int64_t(2));d.compute("less","lt","one","two");
        check(d.as<bool>("less"),"DataBank comparison returns Boolean");
    }
}
