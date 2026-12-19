#pragma once
// Resumable ordered search. Matches are terminal branches; subsequent pumps
// continue with the remaining frontier. A revision change invalidates a search.
class Searches {
    Engine& e;StateBank& state;
public:
    enum class Order{DFS,BFS,Priority};
    struct Item{Id id;std::vector<size_t> path;int64_t score=0;uint64_t serial=0;};
    struct Session{
        Expr goal;std::optional<Expr> prune;Order order;bool expand,unique;size_t levels,revision;
        std::deque<Item> queue;std::unordered_map<uint64_t,std::vector<Id>> visited;
        size_t visits=0;uint64_t serial=0;bool truncated=false;Id last=NONE;size_t parallel_waves=0;
    };
    std::map<std::string,Session> sessions;
    explicit Searches(Engine& engine,StateBank& bank):e(engine),state(bank){}
    static int64_t integer(const std::string& value){
        size_t used=0;auto n=std::stoll(value,&used);if(used!=value.size())throw std::runtime_error("expected integer");return n;
    }
    int64_t rank(Id id){auto next=e.rewrite(e.a.term("Rank",{id}));if(!next||e.a.nodes[*next].arity)throw std::runtime_error("Rank must return integer atom");return integer(e.a.labels[e.a.nodes[*next].tag]);}
    void start(const std::string& name,Id root,Expr goal,Order order,bool expand,bool unique,size_t levels,std::optional<Expr> prune={}){
        if(levels>512||sessions.size()>=128||sessions.count(name)||!e.a.valid(root))throw std::runtime_error("invalid search");
        Depth::variables(goal);if(prune)Depth::variables(*prune);
        Session s{std::move(goal),std::move(prune),order,expand,unique,levels,e.code.size(),{},{},0,0,false,NONE};
        s.queue.push_back({root,{},order==Order::Priority?rank(root):0,0});sessions.emplace(name,std::move(s));
    }
    std::string pump(const std::string& name,size_t budget,LanePool* lanes=nullptr){
        auto& s=sessions.at(name);if(s.revision!=e.code.size())throw std::runtime_error("search invalidated by rule change");
        if(budget>1000000)throw std::runtime_error("search budget");
        struct Preview {
            DepthOverlay overlay;
            bool match=false,prune=false;
            std::exception_ptr error;
            std::optional<Id> expansion;
            explicit Preview(const Engine& e):overlay(e){}
        };
        std::vector<std::unique_ptr<Preview>> previews;
        size_t preview_index=0;
        Sym expand_tag=s.expand?e.a.symbol("Expand"):0,branch_tag=s.expand?e.a.symbol("Branch"):0;
        for(size_t attempt=0;attempt<budget&&!s.queue.empty();++attempt){
            if(lanes&&lanes->size()>1&&s.order==Order::BFS&&preview_index==previews.size()){
                previews.clear();preview_index=0;
                size_t width=std::min({lanes->size()*8,s.queue.size(),budget-attempt});
                if(width>1){
                    for(size_t j=0;j<width;++j)previews.push_back(std::make_unique<Preview>(e));
                    lanes->run(width,[&](size_t j){
                        auto& prev=*previews[j];Id id=s.queue[j].id;
                        try{
                            Engine::Bindings b;b.fill(NONE);prev.match=e.match(s.goal,id,b);
                            if(!prev.match&&s.prune){b.fill(NONE);prev.prune=e.match(*s.prune,id,b);}
                            if(!prev.match&&!prev.prune&&s.expand)prev.expansion=prev.overlay.expand(id,expand_tag);
                        }catch(...){prev.error=std::current_exception();}
                    });
                    ++s.parallel_waves;
                }
            }
            Preview* preview=preview_index<previews.size()?previews[preview_index++].get():nullptr;
            if(s.visits>=1000000)throw std::runtime_error("search lifetime budget exhausted");
            Item item;
            if(s.order==Order::Priority){
                auto it=std::min_element(s.queue.begin(),s.queue.end(),[](auto& a,auto& b){return a.score!=b.score?a.score<b.score:a.serial<b.serial;});
                item=std::move(*it);s.queue.erase(it);
            }else{item=std::move(s.queue.front());s.queue.pop_front();}
            ++s.visits;
            if(s.unique){auto& bucket=s.visited[state.hash(item.id)];bool duplicate=false;for(auto id:bucket)if(e.a.equal(id,item.id)){duplicate=true;break;}if(duplicate)continue;bucket.push_back(item.id);}
            if(preview&&preview->error)std::rethrow_exception(preview->error);
            Engine::Bindings bindings;bindings.fill(NONE);
            if(preview?preview->match:e.match(s.goal,item.id,bindings)){
                s.last=item.id;std::string out="search found visits="+std::to_string(s.visits)+" path=/";
                for(size_t i=0;i<item.path.size();++i){if(i)out+="/";out+=std::to_string(item.path[i]);}
                return out+" "+e.a.show(item.id);
            }
            if(s.prune){bindings.fill(NONE);if(preview?preview->prune:e.match(*s.prune,item.id,bindings))continue;}
            Node branch=e.a.nodes[item.id];
            if(s.expand){
                std::optional<Id> next;
                if(preview){
                    if(preview->expansion){
                        if(preview->overlay.at(*preview->expansion).tag!=branch_tag)throw std::runtime_error("Expand must return Branch");
                        DepthResult result;result.value=*preview->expansion;result.bindings.fill(NONE);
                        preview->overlay.import(result,e.a);next=result.value;
                    }
                }else next=e.rewrite(e.a.term("Expand",{item.id}));
                if(!next)continue;
                branch=e.a.nodes[*next];if(branch.tag!=branch_tag)throw std::runtime_error("Expand must return Branch");
            }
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
    Id result(const std::string& name)const{auto id=sessions.at(name).last;if(id==NONE)throw std::runtime_error("search has no result");return id;}
    void cancel(const std::string& n){if(!sessions.erase(n))throw std::runtime_error("unknown search");}
    std::vector<Id> roots()const{
        std::vector<Id> out;for(auto& pair:sessions){auto& s=pair.second;if(s.last!=NONE)out.push_back(s.last);for(auto& i:s.queue)out.push_back(i.id);for(auto& v:s.visited)out.insert(out.end(),v.second.begin(),v.second.end());}return out;
    }
};
