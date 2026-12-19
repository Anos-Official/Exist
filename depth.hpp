#pragma once
// Depth follows ordered branches until a structural requirement is satisfied.
// Traversal is bounded independently by visited occurrences and branch length.
enum class DepthState {Found,Exhausted,Budget,DepthLimit};
inline const char* depth_name(DepthState state){
    switch(state){case DepthState::Found:return "found";case DepthState::Exhausted:return "exhausted";
    case DepthState::Budget:return "budget";case DepthState::DepthLimit:return "depth-limit";}
    return "unknown";
}
struct DepthResult {
    DepthState state=DepthState::Exhausted;
    size_t visits=0;
    Id value=NONE;
    std::vector<size_t> path;
    std::vector<Id> ancestors;
    Engine::Bindings bindings{};
};
struct Depth {
    Engine& e;
    explicit Depth(Engine& engine):e(engine){}
    static unsigned variables(const Expr& pattern){
        if(pattern.var>=0){if(pattern.var>=16)throw std::runtime_error("invalid depth variable");return 1u<<pattern.var;}
        unsigned mask=0;for(const auto& child:pattern.args)mask|=variables(child);return mask;
    }
    DepthResult search(Id root,const Expr& goal,bool expand=false,size_t budget=1000,size_t levels=512){
        if(!e.a.valid(root)||budget>1000000||levels>512)throw std::runtime_error("invalid depth root or limits");
        variables(goal);
        DepthResult result;bool truncated=false;
        Sym expand_tag=expand?e.a.symbol("Expand"):0,branch_tag=expand?e.a.symbol("Branch"):0;
        auto descend=[&](auto&& self,Id node)->bool{
            if(result.visits==budget){result.state=DepthState::Budget;return true;}
            ++result.visits;Engine::Bindings bindings;bindings.fill(NONE);
            if(e.match(goal,node,bindings)){result.state=DepthState::Found;result.value=node;result.bindings=bindings;return true;}
            Node branch=e.a.nodes.at(node);
            if(expand){
                auto next=e.rewrite(e.a.make_known(expand_tag,&node,1));
                if(!next)return false;
                branch=e.a.nodes.at(*next);
                if(branch.tag!=branch_tag)throw std::runtime_error("Expand must produce Branch");
            }
            if(result.path.size()==levels){truncated|=branch.arity!=0;return false;}
            result.ancestors.push_back(node);
            for(size_t i=0;i<branch.arity;++i){
                result.path.push_back(i);
                if(self(self,branch.args[i]))return true;
                result.path.pop_back();
            }
            result.ancestors.pop_back();return false;
        };
        if(!descend(descend,root))result.state=truncated?DepthState::DepthLimit:DepthState::Exhausted;
        if(result.state!=DepthState::Found){result.path.clear();result.ancestors.clear();}
        return result;
    }
    DepthResult edit(Slots& slots,const std::string& name,const Expr& goal,const Expr& replacement,size_t budget=1000,size_t levels=512){
        if(&slots.e!=&e)throw std::runtime_error("depth engine mismatch");
        if(variables(replacement)&~variables(goal))throw std::runtime_error("unbound depth replacement variable");
        auto result=search(slots.get(name),goal,false,budget,levels);
        if(result.state!=DepthState::Found)return result;
        Id next=e.build(replacement,result.bindings);
        for(size_t i=result.path.size();i>0;--i){
            Node parent=e.a.nodes.at(result.ancestors[i-1]);
            parent.args[result.path[i-1]]=next;
            next=e.a.make_known(parent.tag,parent.args.data(),parent.arity);
        }
        slots.set(name,next);
        return result;
    }
    std::string describe(const DepthResult& result)const{
        std::string out=std::string("depth ")+depth_name(result.state)+" visits="+std::to_string(result.visits);
        if(result.state==DepthState::Found){
            out+=" path=/";for(size_t i=0;i<result.path.size();++i){if(i)out+="/";out+=std::to_string(result.path[i]);}
            out+=" "+e.a.show(result.value);
        }
        return out;
    }
};
