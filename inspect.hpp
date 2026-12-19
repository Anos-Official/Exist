#pragma once
inline std::string disassemble(const Engine& e){
    std::ostringstream o;
    for(size_t i=0;i<e.code.size();++i){
        const auto& c=e.code[i];o<<"rule "<<i<<" registers="<<c.next_reg<<'\n';
        for(auto& t:c.tests){
            if(t.op==MatchOp::Equal)o<<"  EQ r"<<t.src<<", r"<<t.other<<'\n';
            else o<<"  TEST r"<<t.src<<" "<<e.a.labels[t.tag]<<"/"<<unsigned(t.arity)<<" children at r"<<t.other<<'\n';
        }
        for(auto& b:c.builds){o<<"  BUILD r"<<b.dest<<" "<<e.a.labels[b.tag];for(size_t j=0;j<b.arity;++j)o<<" r"<<b.args[j];o<<'\n';}
        o<<"  RETURN r"<<c.result<<'\n';
    }
    return o.str();
}
inline std::string dotquote(const std::string& s){
    std::string out="\"";for(char c:s){if(c=='"'||c=='\\')out+='\\';if(c=='\n')out+="\\n";else out+=c;}return out+'"';
}
inline std::string frontier_dot(const Frontier& f){
    std::ostringstream o;o<<"digraph Frontier {\n";
    for(size_t i=0;i<f.tasks.size();++i){auto& t=f.tasks[i];if(t.name.empty())continue;
        o<<"t"<<i<<" [label="<<dotquote(t.name+" "+task_state_name(t.state))<<"];\n";
        for(auto& s:t.slots)o<<"t"<<i<<" -> "<<dotquote("slot:"+s)<<";\n";
        if(t.join_target!=SIZE_MAX)o<<"t"<<i<<" -> t"<<t.join_target<<" [label=\"join\"];\n";
    }
    return o.str()+"}\n";
}
class EventJournal {
    Slots& slots;
    struct Change{std::string name;Id value;uint64_t rev;};
    std::map<std::string,std::pair<Id,uint64_t>> baseline;
    std::vector<std::vector<Change>> events;
    bool active=false,overflow=false;
public:
    explicit EventJournal(Slots& s):slots(s){}
    ~EventJournal(){slots.audit={};}
    void start(){
        baseline.clear();events.clear();overflow=false;
        for(auto& p:slots.values)baseline[p.first]={p.second,slots.version(p.first)};
        active=true;
        slots.audit=[this](const std::vector<std::string>& names){
            if(!active||overflow)return;
            if(events.size()>=10000){overflow=true;return;}
            std::vector<Change> row;
            try{for(auto& n:names)row.push_back({n,slots.get(n),slots.version(n)});events.push_back(std::move(row));}
            catch(...){overflow=true;}
        };
    }
    bool verify()const{
        if(!active||overflow)return false;
        auto state=baseline;
        for(auto& row:events)for(auto& change:row){
            auto i=state.find(change.name);auto rev=i==state.end()?0:i->second.second;
            if(rev==UINT64_MAX||change.rev!=rev+1)return false;
            state[change.name]={change.value,change.rev};
        }
        if(state.size()!=slots.values.size())return false;
        for(auto& p:state){if(!slots.values.count(p.first)||slots.version(p.first)!=p.second.second||!slots.e.a.equal(p.second.first,slots.get(p.first)))return false;}
        return true;
    }
    std::vector<Id> roots()const{
        std::vector<Id> out;for(auto& p:baseline)out.push_back(p.second.first);
        for(auto& row:events)for(auto& c:row)out.push_back(c.value);
        return out;
    }
    size_t size()const{return events.size();}
    void stop(){active=false;slots.audit={};baseline.clear();events.clear();}
};
