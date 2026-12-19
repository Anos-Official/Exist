#pragma once
// Read-only structural search and a private overlay for rule-generated states.
// Global handles are below 1M; the high bit denotes a lane-private node.
struct DepthOverlay {
    const Engine& e;
    std::vector<Node> nodes;
    explicit DepthOverlay(const Engine& engine):e(engine){}
    const Node& at(Id id)const{return id&StrandProposal::LOCAL?nodes.at(id&~StrandProposal::LOCAL):e.a.nodes.at(id);}
    Id make(Sym tag,const Id* children,size_t n){
        if(!n){auto i=e.a.atoms.find(tag);if(i!=e.a.atoms.end())return i->second;}
        if(nodes.size()>=1000000)throw std::runtime_error("depth lane arena exhausted");
        Node node{tag,static_cast<uint32_t>(n),{}};for(size_t i=0;i<n;++i)node.args[i]=children[i];
        Id id=StrandProposal::LOCAL|static_cast<Id>(nodes.size());nodes.push_back(node);return id;
    }
    bool equal(Id x,Id y,unsigned level=0)const{
        if(level>512)throw std::runtime_error("equality depth budget exhausted");
        if(x==y)return true;
        if(!((x|y)&StrandProposal::LOCAL))return e.a.equal(x,y,level);
        const auto& a=at(x);const auto& b=at(y);
        if(a.tag!=b.tag||a.arity!=b.arity)return false;
        for(size_t j=0;j<a.arity;++j)if(!equal(a.args[j],b.args[j],level+1))return false;
        return true;
    }
    bool match(const Expr& pattern,Id id,Engine::Bindings& b)const{
        if(! (id&StrandProposal::LOCAL)){
            // Bindings may hold private handles, so only use the ordinary
            // matcher when all existing captures are global.
            bool clean=true;for(auto v:b)if(v!=NONE&&(v&StrandProposal::LOCAL)){clean=false;break;}
            if(clean)return e.match(pattern,id,b);
        }
        if(pattern.var>=0){auto& slot=b[pattern.var];if(slot==NONE){slot=id;return true;}return equal(slot,id);}
        const auto& n=at(id);if(n.tag!=pattern.tag||n.arity!=pattern.args.size())return false;
        for(size_t j=0;j<n.arity;++j)if(!match(pattern.args[j],n.args[j],b))return false;
        return true;
    }
    std::optional<Id> expand(Id state,Sym tag){
        Id root=e.wildcards.empty()?NONE:make(tag,&state,1);
        const auto* bucket=e.lookup(tag,1);
        size_t i=0,j=0;std::array<Id,MAX_REGS> regs;
        while((bucket&&i<bucket->size())||j<e.wildcards.size()){
            size_t rule_id=(j==e.wildcards.size()||(bucket&&i<bucket->size()&&(*bucket)[i]<e.wildcards[j]))?(*bucket)[i++]:e.wildcards[j++];
            const auto& rule=e.code[rule_id];regs[0]=root;bool ok=true;
            size_t start=0;
            if(root==NONE){regs[rule.tests.front().other]=state;start=1;}
            for(size_t ti=start;ti<rule.tests.size();++ti){const auto& t=rule.tests[ti];
                if(t.op==MatchOp::Equal){if(!equal(regs[t.src],regs[t.other])){ok=false;break;}continue;}
                const auto& n=at(regs[t.src]);if(n.tag!=t.tag||n.arity!=t.arity){ok=false;break;}
                for(size_t k=0;k<t.arity;++k)regs[t.other+k]=n.args[k];
            }
            if(!ok)continue;
            for(const auto& b:rule.builds){
                if(b.constant!=NONE){regs[b.dest]=b.constant;continue;}
                std::array<Id,4> args;for(size_t k=0;k<b.arity;++k)args[k]=regs[b.args[k]];
                regs[b.dest]=make(b.tag,args.data(),b.arity);
            }
            return regs[rule.result];
        }
        return {};
    }
    std::optional<Id> rewrite(Id root){
        Node node=at(root);auto* bucket=e.lookup(node.tag,node.arity);
        size_t i=0,j=0;std::array<Id,MAX_REGS> regs{};
        while((bucket&&i<bucket->size())||j<e.wildcards.size()){
            size_t id=(j==e.wildcards.size()||(bucket&&i<bucket->size()&&(*bucket)[i]<e.wildcards[j]))?(*bucket)[i++]:e.wildcards[j++];
            auto& rule=e.code[id];regs[0]=root;bool ok=true;
            for(auto& t:rule.tests){
                if(t.op==MatchOp::Equal){if(!equal(regs[t.src],regs[t.other])){ok=false;break;}continue;}
                Node n=at(regs[t.src]);if(n.tag!=t.tag||n.arity!=t.arity){ok=false;break;}
                for(size_t k=0;k<t.arity;++k)regs[t.other+k]=n.args[k];
            }
            if(!ok)continue;
            for(auto& b:rule.builds){
                if(b.constant!=NONE){regs[b.dest]=b.constant;continue;}
                Id args[4]{};for(size_t k=0;k<b.arity;++k)args[k]=regs[b.args[k]];
                regs[b.dest]=make(b.tag,args,b.arity);
            }
            return regs[rule.result];
        }
        return {};
    }
    // Materialize only the winning reachable graph, not speculative garbage.
    void import(DepthResult& result,Arena& arena)const{
        std::vector<Id> copied(nodes.size(),NONE);
        std::vector<Id> work;
        auto mark=[&](Id id){if(id!=NONE&&(id&StrandProposal::LOCAL)&&copied[id&~StrandProposal::LOCAL]==NONE){
            copied[id&~StrandProposal::LOCAL]=0;work.push_back(id);
        }};
        mark(result.value);for(auto id:result.ancestors)mark(id);for(auto id:result.bindings)mark(id);
        while(!work.empty()){auto n=at(work.back());work.pop_back();for(size_t i=0;i<n.arity;++i)mark(n.args[i]);}
        auto resolve=[&](Id id){return id==NONE||!(id&StrandProposal::LOCAL)?id:copied[id&~StrandProposal::LOCAL];};
        // Private node references always point to earlier nodes.
        for(size_t j=0;j<nodes.size();++j)if(copied[j]!=NONE){
            Node n=nodes[j];for(size_t k=0;k<n.arity;++k)n.args[k]=resolve(n.args[k]);
            copied[j]=arena.make_known(n.tag,n.args.data(),n.arity);
        }
        result.value=resolve(result.value);
        for(auto& id:result.ancestors)id=resolve(id);
        for(auto& id:result.bindings)id=resolve(id);
    }
};
struct DepthLane {
    DepthOverlay overlay;
    DepthResult result;
    std::exception_ptr error;
    bool interrupted=false,truncated=false;
    explicit DepthLane(const Engine& e):overlay(e){}
    void run(Id root,const Expr& goal,bool expand,Sym expand_tag,Sym branch_tag,size_t budget,size_t levels,
             const std::atomic<size_t>* best=nullptr,size_t index=0){
        result=DepthResult{};overlay.nodes.clear();error=nullptr;interrupted=truncated=false;
        auto visit=[&](auto&& self,Id node,size_t level)->bool{
            if(best&&(result.visits&255)==0&&index>best->load(std::memory_order_relaxed)){interrupted=true;return true;}
            if(result.visits==budget){result.state=DepthState::Budget;return true;}
            ++result.visits;
            const Node& n=overlay.at(node);
            if(goal.var>=0||(n.tag==goal.tag&&n.arity==goal.args.size())){
                Engine::Bindings bindings;bindings.fill(NONE);
                if((expand?overlay.match(goal,node,bindings):overlay.e.match(goal,node,bindings))){
                    result.state=DepthState::Found;result.value=node;result.bindings=bindings;return true;
                }
            }
            Node branch=n;
            if(expand){
                auto next=overlay.expand(node,expand_tag);
                if(!next)return false;
                branch=overlay.at(*next);
                if(branch.tag!=branch_tag)throw std::runtime_error("Expand must produce Branch");
            }
            if(level==levels){truncated|=branch.arity!=0;return false;}
            for(size_t i=0;i<branch.arity;++i){
                if(self(self,branch.args[i],level+1)){
                    if(result.state==DepthState::Found){result.path.push_back(i);result.ancestors.push_back(node);}
                    return true;
                }
            }
            return false;
        };
        try{
            if(!visit(visit,root,0))result.state=truncated?DepthState::DepthLimit:DepthState::Exhausted;
            std::reverse(result.path.begin(),result.path.end());
            std::reverse(result.ancestors.begin(),result.ancestors.end());
        }catch(...){error=std::current_exception();}
    }
};
