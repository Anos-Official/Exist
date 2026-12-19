#pragma once
// Resumable ordered search. Matches are terminal branches; subsequent pumps
// continue with the remaining frontier. A revision change invalidates a search.
class Searches {
    Engine& e;StateBank& state;
public:
    enum class Order{DFS,BFS,Priority};
    struct Item{Id id;std::vector<size_t> path;int64_t score=0;uint64_t serial=0;};
    struct Memo{bool match=false,prune=false;Id expansion=NONE;};
    struct Session{
        Expr goal;std::optional<Expr> prune;Order order;bool expand,unique;size_t levels,revision;
        std::deque<Item> queue;std::unordered_map<uint64_t,std::vector<Id>> visited;
        size_t visits=0;uint64_t serial=0;bool truncated=false;Id last=NONE;size_t parallel_waves=0;std::map<Id,Memo> memo{};size_t reused=0;bool constraint=false;bool typed=false;
    };
    std::map<std::string,Session> sessions;
    explicit Searches(Engine& engine,StateBank& bank):e(engine),state(bank){}
    static int64_t integer(const std::string& value){
        size_t used=0;auto n=std::stoll(value,&used);if(used!=value.size())throw std::runtime_error("expected integer");return n;
    }
    int64_t rank(Id id){auto next=e.rewrite(e.a.term("Rank",{id}));if(!next)throw std::runtime_error("Rank must return integer atom");auto value=e.intrinsics?e.normalize(*next):*next;if(e.a.nodes[value].arity)throw std::runtime_error("Rank must return integer atom");auto label=e.a.labels[e.a.nodes[value].tag];return integer(label.rfind("I64.",0)==0?label.substr(4):label);}
    void start(const std::string& name,Id root,Expr goal,Order order,bool expand,bool unique,size_t levels,std::optional<Expr> prune={},bool constraint=false){
        if(levels>512||sessions.size()>=128||sessions.count(name)||!e.a.valid(root))throw std::runtime_error("invalid search");
        Depth::variables(goal);if(prune)Depth::variables(*prune);
        Session s{std::move(goal),std::move(prune),order,expand,unique,levels,e.code.size(),{},{},0,0,false,NONE};
        s.constraint=constraint;s.typed=e.intrinsics;s.queue.push_back({root,{},order==Order::Priority?rank(root):0,0});sessions.emplace(name,std::move(s));
    }
    std::string pump(const std::string& name,size_t budget,LanePool* lanes=nullptr){
        auto& s=sessions.at(name);if(s.revision!=e.code.size()||s.typed!=e.intrinsics)throw std::runtime_error("search invalidated by rule or intrinsic mode change");
        if(budget>1000000)throw std::runtime_error("search budget");
        struct Preview {
            DepthOverlay overlay;
            bool match=false,prune=false;
            std::exception_ptr error;
            std::optional<Id> expansion;
            explicit Preview(const Engine& e):overlay(e){}
        };
        std::map<Id,std::unique_ptr<Preview>> previews;
        Sym expand_tag=s.expand?e.a.symbol("Expand"):0,branch_tag=s.expand?e.a.symbol("Branch"):0;
        for(size_t attempt=0;attempt<budget&&!s.queue.empty();++attempt){
            auto best=s.queue.begin();
            if(s.order==Order::Priority)best=std::min_element(s.queue.begin(),s.queue.end(),[](auto& a,auto& b){return a.score!=b.score?a.score<b.score:a.serial<b.serial;});
            if(lanes&&lanes->size()>1&&!previews.count(best->id)&&!s.memo.count(best->id)){
                if(previews.size()>128)previews.clear();
                std::vector<Id> ids;
                std::set<Id> selected;
                auto add=[&](Id id){if(!s.memo.count(id)&&!previews.count(id)&&selected.insert(id).second)ids.push_back(id);};
                add(best->id);
                size_t width=std::min({lanes->size()*8,s.queue.size(),budget-attempt});
                for(auto& item:s.queue){if(ids.size()>=width)break;add(item.id);}
                if(ids.size()>1){
                    std::vector<Preview*> work;
                    for(auto id:ids){auto p=std::make_unique<Preview>(e);work.push_back(p.get());previews.emplace(id,std::move(p));}
                    lanes->run(ids.size(),[&](size_t j){
                        auto& prev=*work[j];Id id=ids[j];
                        try{
                            Engine::Bindings b;b.fill(NONE);prev.match=e.match(s.goal,id,b);
                            if((!prev.match||s.constraint)&&s.prune){b.fill(NONE);prev.prune=e.match(*s.prune,id,b);}
                            if(s.expand&&!prev.prune&&(!prev.match||s.constraint))prev.expansion=prev.overlay.expand(id,expand_tag);
                        }catch(...){prev.error=std::current_exception();}
                    });
                    ++s.parallel_waves;
                }
            }
            std::unique_ptr<Preview> owned;
            if(auto it=previews.find(best->id);it!=previews.end()){owned=std::move(it->second);previews.erase(it);}
            Preview* preview=owned.get();
            if(s.visits>=1000000)throw std::runtime_error("search lifetime budget exhausted");
            Item item;
            if(s.order==Order::Priority){
                auto it=std::min_element(s.queue.begin(),s.queue.end(),[](auto& a,auto& b){return a.score!=b.score?a.score<b.score:a.serial<b.serial;});
                item=std::move(*it);s.queue.erase(it);
            }else{item=std::move(s.queue.front());s.queue.pop_front();}
            ++s.visits;
            if(s.unique){auto& bucket=s.visited[state.hash(item.id)];bool duplicate=false;for(auto id:bucket)if(e.a.equal(id,item.id)){duplicate=true;break;}if(duplicate)continue;bucket.push_back(item.id);}
            if(preview&&preview->error)std::rethrow_exception(preview->error);
            auto known=s.memo.find(item.id);bool hit=known!=s.memo.end();if(hit)++s.reused;
            Engine::Bindings bindings;bindings.fill(NONE);
            bool matched=hit?known->second.match:preview?preview->match:e.match(s.goal,item.id,bindings);
            if(matched&&s.constraint&&!hit){
                auto check=e.rewrite(e.a.term("Check",{item.id}));
                matched=false;
                if(check){auto result=e.intrinsics?e.normalize(*check):*check;const auto& n=e.a.nodes[result];
                    matched=(!n.arity&&e.a.labels[n.tag]=="True")||(e.intrinsics&&gate_truth(e.a,result).value_or(false));}
            }
            if(matched){
                if(s.memo.size()<10000)s.memo[item.id]={true,false,NONE};
                s.last=item.id;std::string out="search found visits="+std::to_string(s.visits)+" path=/";
                for(size_t i=0;i<item.path.size();++i){if(i)out+="/";out+=std::to_string(item.path[i]);}
                return out+" "+e.a.show(item.id);
            }
            bool pruned=false;
            if(s.prune){bindings.fill(NONE);pruned=hit?known->second.prune:preview?preview->prune:e.match(*s.prune,item.id,bindings);}
            if(pruned){if(s.memo.size()<10000)s.memo[item.id]={false,true,NONE};continue;}
            Node branch=e.a.nodes[item.id];
            if(s.expand){
                std::optional<Id> next;
                if(hit){if(known->second.expansion!=NONE)next=known->second.expansion;}
                else if(preview){
                    if(preview->expansion){
                        if(preview->overlay.at(*preview->expansion).tag!=branch_tag)throw std::runtime_error("Expand must return Branch");
                        DepthResult result;result.value=*preview->expansion;result.bindings.fill(NONE);
                        preview->overlay.import(result,e.a);next=result.value;
                    }
                }else next=e.rewrite(e.a.term("Expand",{item.id}));
                if(!next){if(s.memo.size()<10000)s.memo[item.id]={false,false,NONE};continue;}
                if(s.memo.size()<10000)s.memo[item.id]={false,false,*next};
                branch=e.a.nodes[*next];if(branch.tag!=branch_tag)throw std::runtime_error("Expand must return Branch");
            }
            if(!s.expand&&s.memo.size()<10000)s.memo[item.id]={false,false,NONE};
            if(item.path.size()==s.levels){s.truncated|=branch.arity!=0;continue;}
            if(s.queue.size()+branch.arity>100000)throw std::runtime_error("search frontier budget exhausted");
            for(size_t j=0;j<branch.arity;++j){
                size_t i=s.order==Order::DFS?branch.arity-1-j:j;
                auto path=item.path;path.push_back(i);Id child=branch.args[i];
                Item next{child,std::move(path),s.order==Order::Priority?rank(child):0,++s.serial};
                if(s.order==Order::DFS)s.queue.push_front(std::move(next));else s.queue.push_back(std::move(next));
            }
        }
        return "search "+std::string(s.queue.empty()?(s.truncated?"depth-limit":"exhausted"):"pending")+" visits="+std::to_string(s.visits);
    }
    void rebase(const std::string& name,Id root){
        auto& s=sessions.at(name);if(!e.a.valid(root))throw std::runtime_error("invalid search root");
        if(s.revision!=e.code.size()||s.typed!=e.intrinsics){s.memo.clear();s.revision=e.code.size();s.typed=e.intrinsics;}
        s.queue.clear();s.visited.clear();s.visits=0;s.serial=0;s.truncated=false;s.last=NONE;
        s.queue.push_back({root,{},s.order==Order::Priority?rank(root):0,0});
    }
    Id result(const std::string& name)const{auto id=sessions.at(name).last;if(id==NONE)throw std::runtime_error("search has no result");return id;}
    void cancel(const std::string& n){if(!sessions.erase(n))throw std::runtime_error("unknown search");}
    std::vector<Id> roots()const{
        std::vector<Id> out;for(auto& pair:sessions){auto& s=pair.second;if(s.last!=NONE)out.push_back(s.last);for(auto& i:s.queue)out.push_back(i.id);for(auto& v:s.visited)out.insert(out.end(),v.second.begin(),v.second.end());for(auto& m:s.memo){out.push_back(m.first);if(m.second.expansion!=NONE)out.push_back(m.second.expansion);}}return out;
    }
};
