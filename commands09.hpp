#pragma once
struct Extensions09 {
    Slots& s;Frontier& f;Batches& b;Engine& e;Arena& a;
    StateBank state;Flow flow;Searches searches;DataBank data;Systems systems;Journal journal;AsyncHost host;EventJournal events;ReplayTape tape;Modifiers modifiers;
    Extensions09(Slots& slots,Frontier& frontier,Batches& batches,std::optional<std::filesystem::path> root,std::optional<uint16_t> port={},const std::string& endpoint="127.0.0.1"):
        s(slots),f(frontier),b(batches),e(s.e),a(e.a),state(s),flow(s),searches(e,state),systems(s,root),journal(e),host(systems,port,endpoint),events(s),modifiers(s,f,b,data){systems.register_adapter("reverse",exa_reverse_buffer);}
    std::vector<Id> roots(){
        auto out=b.roots();auto append=[&](std::vector<Id> r){out.insert(out.end(),r.begin(),r.end());};
        append(state.roots());append(flow.roots());append(searches.roots());append(systems.roots());append(journal.roots());append(events.roots());append(modifiers.roots());return out;
    }
    static std::string encode_bytes(std::string prefix,const char* bytes,size_t n){
        static constexpr char hex[]="0123456789abcdef";prefix.reserve(prefix.size()+n*2);
        for(size_t i=0;i<n;++i){auto c=static_cast<unsigned char>(bytes[i]);prefix+=hex[c>>4];prefix+=hex[c&15];}return prefix;
    }
    static std::string decode_bytes(const std::string& text){
        if(text.size()%2||text.size()>2000000)throw std::runtime_error("invalid encoded bytes");
        auto nibble=[](char c)->unsigned{if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;throw std::runtime_error("invalid encoded bytes");};
        std::string out;out.reserve(text.size()/2);for(size_t i=0;i<text.size();i+=2)out+=char(nibble(text[i])*16+nibble(text[i+1]));return out;
    }
    bool command(const std::string& cmd,Parser& p){
        auto ground=[&](){return p.value();};
        auto require=[&](const std::string& word){if(p.name()!=word)throw std::runtime_error("expected "+word);};
        auto names=[&](){std::vector<std::string> out;do{out.push_back(p.name());}while(p.eat(","));return out;};
        auto print=[&](const std::string& str){std::cout<<str<<'\n';};
        if(cmd=="modifiers"){auto mode=p.name();p.end();if(mode!="on"&&mode!="off")throw std::runtime_error("expected on or off");modifiers.automatic=mode=="on";}
        else if(cmd=="modstats"){p.end();print(modifiers.stats());}
        else if(cmd=="modtrim"){p.end();modifiers.maintenance(true);}
        else if(cmd=="pipelinequeue"){auto name=p.name();require("from");auto src=p.name();require("into");auto dest=p.name();p.end();modifiers.enqueue(name,src,dest);}
        else if(cmd=="pipelinepump"){size_t budget=p.more()?p.number(256):256;p.end();print("pipelines completed="+std::to_string(modifiers.pump_pipelines(budget)));print(b.stats());}
        else if(cmd=="pipelinecancel"){auto name=p.name();p.end();print(modifiers.cancel_pipeline(name)?"cancelled":"not pending");}
        else if(cmd=="pipelinejobs"){p.end();print(modifiers.pipeline_status());}
        else if(cmd=="pipeline"){auto src=p.name();require("into");auto dest=p.name();p.end();modifiers.pipeline(src,dest);print(b.stats());}
        else if(cmd=="modstore"||cmd=="modemit"){
            auto name=p.name();
            auto packet=[&](){if(p.eat("="))return ModifierPacket(ground());auto kind=p.name();return modifiers.capture(kind,p.name());}();
            p.end();if(cmd=="modstore")modifiers.store(name,std::move(packet));else modifiers.director().emit(name,std::move(packet));
        }
        else if(cmd=="modload"){auto key=p.name();require("into");auto dest=p.name();p.end();modifiers.porter().publish(dest,modifiers.load(key));}
        else if(cmd=="moddrop"){auto key=p.name();p.end();modifiers.drop(key);}
        else if(cmd=="modmemo"){auto src=p.name();require("into");auto dest=p.name();p.end();s.set(dest,modifiers.banker().transform(s.get(src)));}
        else if(cmd=="modcopy"){auto kind=p.name(),src=p.name();require("into");auto dest=p.name();p.end();modifiers.copy(kind,src,dest);}
        else if(cmd=="modwork"){auto kind=p.name(),src=p.name();require("into");auto dest=p.name();p.end();modifiers.work(kind,src,dest);}
        else if(cmd=="modroute"){
            auto topic=p.name();require("to");auto role=p.name(),target=p.name();std::string next;
            if(p.more()){require("then");next=p.name();}p.end();
            ModifierRole r;
            if(role=="worker")r=ModifierRole::Worker;else if(role=="banker")r=ModifierRole::Banker;
            else if(role=="porter")r=ModifierRole::Porter;else if(role=="director")r=ModifierRole::Director;else throw std::runtime_error("unknown Modifier role");
            modifiers.route(topic,r,target,next);
        }
        else if(cmd=="modcancel"){p.end();print(modifiers.director().cancel()?"cancelled":"empty");}
        else if(cmd=="modpump"){auto budget=p.number(1000000);p.end();print("Modifier deliveries="+std::to_string(modifiers.pump(budget)));}
        else if(cmd=="collect"||cmd=="collectminor"){p.end();print("reclaimed "+std::to_string(f.collect(roots(),cmd=="collectminor"))+" nodes; live "+std::to_string(a.live()));}
        else if(cmd=="memorylimit"){auto n=p.number();p.end();if(n<a.live())throw std::runtime_error("limit below live nodes");a.node_limit=n;}
        else if(cmd=="datalimit"){auto n=p.number(1024ull*1024*1024);p.end();data.limit(n);}
        else if(cmd=="regionlimit"){auto name=p.name();auto n=p.number();p.end();state.region_limit(name,n);}
        else if(cmd=="pin"||cmd=="region"){auto name=p.name();auto root=ground();p.end();if(cmd=="pin")state.pin(name,root);else state.region(name,root);}
        else if(cmd=="unpin"||cmd=="release"){auto name=p.name();p.end();if(cmd=="unpin")state.unpin(name);else state.release(name);}
        else if(cmd=="intern"){auto name=p.name();auto root=ground();p.end();s.set(name,state.intern(root));}
        else if(cmd=="hash"){auto root=ground();p.end();print(std::to_string(state.hash(root)));}
        else if(cmd=="branch"){auto name=p.name();require("on");auto deps=names();p.end();state.branch(name,deps);}
        else if(cmd=="branchset"){auto name=p.name(),slot=p.name();if(!p.eat("="))throw std::runtime_error("expected =");auto value=ground();p.end();state.set(name,slot,value);}
        else if(cmd=="branchrun"||cmd=="branchshow"){auto name=p.name(),slot=p.name();p.end();if(cmd=="branchrun")state.apply(name,slot);print(a.show(state.get(name,slot)));}
        else if(cmd=="merge"||cmd=="discard"){auto name=p.name();p.end();if(cmd=="merge")print(state.merge(name)?"merged":"conflict");else state.discard(name);}
        else if(cmd=="flowinput"){auto name=p.name();require("on");auto slot=p.name();p.end();flow.source(name,slot);}
        else if(cmd=="flownode"){auto name=p.name();if(!p.eat("="))throw std::runtime_error("expected =");auto tag=p.symbol();std::vector<std::string> deps;if(p.more()){require("on");deps=names();}p.end();flow.node(name,tag,deps);}
        else if(cmd=="flowrun"){auto name=p.name();std::string dest;if(p.more()){require("into");dest=p.name();}p.end();auto value=flow.run(name,f.pool().lanes);if(!dest.empty())s.set(dest,value);print(a.show(value));print(flow.summary());}
        else if(cmd=="flowshow"){auto name=p.name();p.end();print(a.show(flow.get(name)));}
        else if(cmd=="flowclear"){p.end();flow.clear();}
        else if(cmd=="fold"){auto name=p.name();require("using");auto tag=p.symbol();require("from");auto seed=ground();require("into");auto dest=p.name();bool resolved=p.eat("resolved");p.end();s.set(dest,fold(e,b.get(name),tag,seed,resolved));}
        else if(cmd=="search"){
            auto name=p.name();if(!p.eat("="))throw std::runtime_error("expected =");auto root=ground();require("until");auto goal=p.expr();
            auto order=Searches::Order::DFS;bool expand=false,unique=false,constraint=false;size_t levels=512;std::optional<Expr> prune;
            while(p.more()){auto opt=p.name();if(opt=="bfs")order=Searches::Order::BFS;else if(opt=="dfs")order=Searches::Order::DFS;
                else if(opt=="priority")order=Searches::Order::Priority;else if(opt=="expand")expand=true;else if(opt=="unique")unique=true;
                else if(opt=="constraint")constraint=true;else if(opt=="levels")levels=p.number(512);else if(opt=="prune")prune=p.expr();else throw std::runtime_error("unknown search option");}
            p.end();searches.start(name,root,std::move(goal),order,expand,unique,levels,std::move(prune),constraint);
        }
        else if(cmd=="searchpump"){auto name=p.name();auto budget=p.number();p.end();print(searches.pump(name,budget,&f.pool().lanes));}
        else if(cmd=="searchget"){auto name=p.name();require("into");auto dest=p.name();p.end();s.set(dest,searches.result(name));}
        else if(cmd=="searchrebase"){auto name=p.name();auto root=ground();p.end();searches.rebase(name,root);}
        else if(cmd=="searchcancel"){auto name=p.name();p.end();searches.cancel(name);}
        else if(cmd=="recordtraces"){auto mode=p.name();p.end();if(mode!="on"&&mode!="off")throw std::runtime_error("expected on or off");e.record_traces=mode=="on";}
        else if(cmd=="intrinsics"){auto mode=p.name();p.end();if(mode!="on"&&mode!="off")throw std::runtime_error("expected on or off");e.intrinsics=mode=="on";}
        else if(cmd=="speculation"){auto mode=p.name();p.end();if(mode!="on"&&mode!="off")throw std::runtime_error("expected on or off");f.speculative=mode=="on";}
        else if(cmd=="priority"){auto task=p.name();auto priority=p.integer();auto deadline=p.more()?p.number(SIZE_MAX):UINT64_MAX;p.end();if(priority<-100||priority>100)throw std::runtime_error("priority range");f.configure(f.lookup(task),static_cast<int>(priority),deadline);}
        else if(cmd=="taskgroup"){auto task=p.name(),group=p.name();p.end();f.join_group(f.lookup(task),group);}
        else if(cmd=="groupcancel"||cmd=="groupdone"){auto group=p.name();p.end();print(cmd=="groupcancel"?std::to_string(f.cancel_group(group)):(f.group_done(group)?"done":"pending"));}
        else if(cmd=="join"){auto task=p.name();require("into");auto dest=p.name();p.end();auto& t=f.tasks[f.lookup(task)];if(t.state==TaskState::Done){s.set(dest,t.continuation);print("joined");}else print(f.terminal(t.state)?"failed":"pending");}
        else if(cmd=="channel"){auto name=p.name();auto cap=p.number(100000);require("on");auto slot=p.name();p.end();systems.channel(name,cap,slot);}
        else if(cmd=="send"){auto name=p.name();auto value=ground();p.end();print(systems.send(name,value)?"sent":"full");}
        else if(cmd=="recv"){auto name=p.name();require("into");auto dest=p.name();p.end();print(systems.recv(name,dest)?"received":"empty");}
        else if(cmd=="pulse"){auto slot=p.name();auto value=ground();p.end();systems.pulse(slot,value);}
        else if(cmd=="floatfield"){auto name=p.name();auto r=p.number(),c=p.number();auto value=p.name();p.end();double x=parse_float(value);data.float_fill(name,r,c,x);}
        else if(cmd=="floatmap"){auto src=p.name(),dest=p.name(),op=p.name(),value=p.name();p.end();double x=parse_float(value);modifiers.float_map(src,dest,op,x);}
        else if(cmd=="floatzip"){auto x=p.name(),y=p.name(),dest=p.name(),op=p.name();p.end();modifiers.float_map(x,dest,op,0,y);}
        else if(cmd=="floatget"){auto src=p.name();auto r=p.number(),c=p.number();auto dest=p.name();p.end();auto& field=data.as<FloatField>(src);if(r>=field.rows||c>=field.cols)throw std::runtime_error("field bounds");data.set(dest,field.cells[r*field.cols+c]);}
        else if(cmd=="floatset"){auto name=p.name();auto r=p.number(),c=p.number();auto value=p.name();p.end();double x=parse_float(value);data.float_put(name,r,c,x);}
        else if(cmd=="floatregion"){auto src=p.name(),dest=p.name();auto r=p.number(),c=p.number(),rows=p.number(),cols=p.number();p.end();data.float_region(src,dest,r,c,rows,cols);}
        else if(cmd=="floatstencil"||cmd=="floatmatmul"||cmd=="floatconvolve"){
            auto src=p.name(),other=p.name();std::string dest=other;if(cmd!="floatstencil")dest=p.name();p.end();data.float_transform(src,other,dest,cmd,f.pool().lanes);}
        else if(cmd=="floatsum"){auto src=p.name(),dest=p.name();p.end();data.set(dest,data.float_sum(src));}
        else if(cmd=="recordset"){auto src=p.name(),key=p.name(),value=p.name(),dest=p.name();p.end();data.record_set(src,key,value,dest);}
        else if(cmd=="data"){
            auto name=p.name();if(!p.eat("="))throw std::runtime_error("expected =");auto type=p.name();
            if(type=="int"){auto v=p.integer();p.end();data.set(name,v);}
            else if(type=="float"){auto t=p.name();auto v=parse_float(t);p.end();data.set(name,v);}
            else if(type=="bool"){auto t=p.name();if(t!="true"&&t!="false")throw std::runtime_error("invalid bool");p.end();data.set(name,t=="true");}
            else if(type=="string"){auto t=p.quoted();p.end();data.set(name,std::move(t));}
            else if(type=="buffer"){auto t=p.quoted();p.end();data.set(name,DataBank::Buffer(t.begin(),t.end()));}
            else throw std::runtime_error("unknown data type");
        }
        else if(cmd=="dataop"){auto dest=p.name(),op=p.name(),x=p.name(),y=p.name();p.end();data.compute(dest,op,x,y);}
        else if(cmd=="datacopy"){auto src=p.name(),dest=p.name();p.end();modifiers.copy_data(src,dest);}
        else if(cmd=="datadrop"){auto name=p.name();p.end();data.drop(name);}
        else if(cmd=="datashow"){auto name=p.name();p.end();print(data.describe(name));}
        else if(cmd=="datatoslot"){auto name=p.name();require("into");auto dest=p.name();p.end();auto value=data.get(name);
            if(auto n=std::get_if<int64_t>(&value->data))s.set(dest,a.atom("I64."+std::to_string(*n)));
            else if(auto n=std::get_if<double>(&value->data)){std::ostringstream out;out<<"F64."<<std::setprecision(std::numeric_limits<double>::max_digits10)<<*n;s.set(dest,a.atom(out.str()));}
            else if(auto n=std::get_if<bool>(&value->data))s.set(dest,a.atom(*n?"B1.true":"B1.false"));
            else if(auto n=std::get_if<std::string>(&value->data))s.set(dest,a.atom(encode_bytes("Text.",n->data(),n->size())));
            else if(auto n=std::get_if<DataBank::Buffer>(&value->data))s.set(dest,a.atom(encode_bytes("Bytes.",reinterpret_cast<const char*>(n->data()),n->size())));
            else throw std::runtime_error("scalar or buffer bridge required");}
        else if(cmd=="slottodata"){
            auto name=p.name();require("into");auto dest=p.name();p.end();auto id=s.get(name);const auto& node=a.nodes[id];const auto& label=a.labels[node.tag];
            if(node.arity)throw std::runtime_error("bridge requires packed scalar, Text or Bytes atom");
            if(label.rfind("I64.",0)==0)data.set(dest,Searches::integer(label.substr(4)));
            else if(label.rfind("F64.",0)==0){uint64_t bits=uint64_t(node.args[0])|(uint64_t(node.args[1])<<32);double value;std::memcpy(&value,&bits,8);data.set(dest,value);}
            else if(label=="B1.true"||label=="B1.false")data.set(dest,label=="B1.true");
            else if(label.rfind("Text.",0)==0)data.set(dest,decode_bytes(label.substr(5)));
            else if(label.rfind("Bytes.",0)==0){auto bytes=decode_bytes(label.substr(6));data.set(dest,DataBank::Buffer(bytes.begin(),bytes.end()));}
            else throw std::runtime_error("bridge requires packed scalar, Text or Bytes atom");
        }
        else if(cmd=="record"){auto name=p.name();std::vector<std::pair<std::string,std::string>> fields;do{auto key=p.name();if(!p.eat("="))throw std::runtime_error("expected =");fields.emplace_back(key,p.name());}while(p.eat(","));p.end();data.record(name,fields);}
        else if(cmd=="recordget"){auto name=p.name(),key=p.name(),dest=p.name();p.end();data.record_get(name,key,dest);}
        else if(cmd=="field"){auto name=p.name();auto rows=p.number(),cols=p.number();auto value=p.integer();p.end();data.fill(name,rows,cols,value);}
        else if(cmd=="fieldmap"){auto src=p.name(),dest=p.name(),op=p.name();auto value=p.integer();p.end();modifiers.field_map(src,dest,op,value);}
        else if(cmd=="fieldzip"){auto x=p.name(),y=p.name(),dest=p.name(),op=p.name();p.end();modifiers.field_zip(x,y,dest,op);}
        else if(cmd=="fieldstencil"){auto src=p.name(),dest=p.name();p.end();data.stencil(src,dest,f.pool().lanes);}
        else if(cmd=="fieldregion"){auto src=p.name(),dest=p.name();auto r=p.number(),c=p.number(),rows=p.number(),cols=p.number();p.end();data.region(src,dest,r,c,rows,cols);}
        else if(cmd=="fieldsum"){auto src=p.name(),dest=p.name();p.end();data.set(dest,data.sum(src));}
        else if(cmd=="fieldget"){auto src=p.name();auto r=p.number(),c=p.number();auto dest=p.name();p.end();auto& field=data.as<DataBank::Field>(src);if(r>=field.rows||c>=field.cols)throw std::runtime_error("field bounds");data.set(dest,field.cells[r*field.cols+c]);}
        else if(cmd=="fieldset"){auto name=p.name();auto r=p.number(),c=p.number();auto value=p.integer();p.end();data.put(name,r,c,value);}
        else if(cmd=="fieldmatmul"||cmd=="fieldconvolve"){auto x=p.name(),y=p.name(),dest=p.name();p.end();if(cmd=="fieldmatmul")data.matmul(x,y,dest,f.pool().lanes);else data.convolution(x,y,dest,f.pool().lanes);}
        else if(cmd=="wav"){auto src=p.name(),dest=p.name();auto rate=p.number(192000),channels=p.number(2);p.end();data.set(dest,wav_pcm16(data.as<DataBank::Buffer>(src),rate,channels));}
        else if(cmd=="ppm"){auto src=p.name(),dest=p.name();auto w=p.number(1000),h=p.number(1000);p.end();data.set(dest,ppm_rgb(data.as<DataBank::Buffer>(src),w,h));}
        else if(cmd=="asyncread"){auto job=p.name(),file=p.quoted();p.end();if(tape.submit("read "+job+" "+file))host.read(job,file);}
        else if(cmd=="asyncwrite"){auto job=p.name(),src=p.name(),file=p.quoted();p.end();if(tape.submit("write "+job+" "+file,data.as<DataBank::Buffer>(src)))host.write(job,file,data.as<DataBank::Buffer>(src));}
        else if(cmd=="asynccall"){auto job=p.name(),name=p.name(),src=p.name();p.end();if(tape.submit("adapter "+job+" "+name,data.as<DataBank::Buffer>(src)))host.adapter(job,name,data.as<DataBank::Buffer>(src));}
        else if(cmd=="asyncnetwork"){auto job=p.name(),src=p.name();p.end();if(tape.submit("network "+job,data.as<DataBank::Buffer>(src)))host.network(job,data.as<DataBank::Buffer>(src));}
        else if(cmd=="hostpoll"||cmd=="hostwait"){auto job=p.name(),dest=p.name();p.end();auto result=tape.poll(cmd+" "+job,host,job,cmd=="hostwait");if(result){data.set(dest,std::move(*result));print("completed");}else print("pending");}
        else if(cmd=="hostcall"){auto name=p.name(),src=p.name(),dest=p.name();p.end();data.set(dest,systems.call(name,data.as<DataBank::Buffer>(src)));}
        else if(cmd=="emitcpp"||cmd=="emitwasm"){auto filename=p.quoted();p.end();systems.write(filename,cmd=="emitcpp"?Targets::cpp(e):Targets::wasm(e));}
        else if(cmd=="emitgpurules"){auto filename=p.quoted();p.end();systems.write(filename,gpu_rules(e));}
        else if(cmd=="gpuarena"){auto filename=p.quoted();p.end();DataBank::Buffer bytes;for(auto& n:a.nodes){uint32_t values[]{n.tag|(uint32_t(n.arity)<<29),n.args[0],n.args[1],n.args[2],n.args[3]};for(auto word:values)for(unsigned k=0;k<4;++k)bytes.push_back(uint8_t(word>>(k*8)));}systems.write(filename,bytes);}
        else if(cmd=="gpuroot"){auto slot=p.name();p.end();print(std::to_string(s.get(slot)));}
        else if(cmd=="emitgpu"){auto op=p.name(),filename=p.quoted();p.end();systems.write(filename,Targets::shader(op));}
        else if(cmd=="saveimage"){auto filename=p.quoted();p.end();systems.write(filename,RuleImage::save(e));}
        else if(cmd=="sandboxrun"){
            auto file=p.quoted();auto source=p.value();require("into");auto dest=p.name();p.end();
            Arena isolated;isolated.node_limit=10000;Engine sandbox(isolated,Backend::Compiled);
            RuleImage::load(sandbox,systems.read(file),true);
            auto translate=[&](auto&& self,Id id,size_t depth)->Id{if(depth>128)throw std::runtime_error("sandbox input depth");Node x=a.nodes[id];std::vector<Id> children;for(size_t j=0;j<x.arity;++j)children.push_back(self(self,x.args[j],depth+1));return isolated.make(isolated.symbol(a.labels[x.tag]),children);};
            auto result=sandbox.normalize(translate(translate,source,0),1000);
            auto import=[&](auto&& self,Id id,size_t depth)->Id{if(depth>128)throw std::runtime_error("sandbox result depth");Node n=isolated.nodes[id];std::vector<Id> children;for(size_t j=0;j<n.arity;++j)children.push_back(self(self,n.args[j],depth+1));return a.make(a.symbol(isolated.labels[n.tag]),children);};
            s.set(dest,import(import,result,0));
        }
        else if(cmd=="loadimage"){auto filename=p.quoted();bool restore=p.eat("mode");p.end();auto count=RuleImage::load(e,systems.read(filename),restore);if(count)for(auto id:std::vector<size_t>(f.parked.begin(),f.parked.end()))if(f.tasks[id].unmatched)f.wake(id);print("loaded rules="+std::to_string(count));}
        else if(cmd=="fileload"){auto filename=p.quoted(),dest=p.name();p.end();data.set(dest,systems.read(filename));}
        else if(cmd=="filesave"){auto src=p.name(),filename=p.quoted();p.end();systems.write(filename,data.as<DataBank::Buffer>(src));}
        else if(cmd=="clock"){auto dest=p.name();p.end();data.set(dest,tape.clock());}
        else if(cmd=="taperecord"){p.end();tape.start();}
        else if(cmd=="tapesave"){auto file=p.quoted();p.end();systems.write(file,tape.save());}
        else if(cmd=="tapeload"){auto file=p.quoted();p.end();tape.load(systems.read(file));}
        else if(cmd=="tapeverify"){p.end();print(tape.complete()?"tape complete":"tape incomplete");}
        else if(cmd=="tapestop"){p.end();tape.stop();}
        else if(cmd=="auditstart"){p.end();events.start();}
        else if(cmd=="auditverify"){p.end();print(std::string(events.verify()?"audit confirmed ":"audit mismatch ")+std::to_string(events.size()));}
        else if(cmd=="auditstop"){p.end();events.stop();}
        else if(cmd=="disasm"){p.end();print(disassemble(e));}
        else if(cmd=="frontierdot"){auto filename=p.quoted();p.end();auto dot=frontier_dot(f);systems.write(filename,DataBank::Buffer(dot.begin(),dot.end()));}
        else if(cmd=="applymany"){auto list=names();p.end();std::vector<Id> roots;for(auto& n:list)roots.push_back(s.get(n));auto result=b.executor.apply(roots,f.pool().lanes);s.commit(list,result.data());}
        else if(cmd=="batchchain"){auto src=p.name(),dest=p.name();auto rounds=p.number(1000);p.end();auto values=b.get(src);if(e.intrinsics||e.backend==Backend::Interpreted){for(size_t i=0;i<rounds;++i)values=b.executor.apply(values,f.pool().lanes);}else{FusedBatch fused(e);fused.plan(values,rounds,f.pool().lanes);values=fused.results();}b.set(dest,std::move(values));}
        else if(cmd=="tracecompile"){auto root=ground();p.end();auto plan=e.trace_plan(root,true);print(plan?"trace steps="+std::to_string(plan->steps):"no safe trace");}
        else if(cmd=="tracecode"){auto root=ground();p.end();auto plan=e.trace_plan(root,true);if(!plan||!plan->native)print("no native trace");else{
            auto* bytes=reinterpret_cast<const uint8_t*>(plan->native->call);std::ostringstream out;out<<std::hex<<std::setfill('0');
            for(size_t i=0;i<plan->native->size;++i)out<<std::setw(2)<<unsigned(bytes[i])<<(i%16==15?'\n':' ');
            print(out.str());}}
        else if(cmd=="journal"){auto name=p.name();auto root=ground();auto count=p.number(1000);p.end();journal.record(name,root,count);print(journal.show(name));}
        else if(cmd=="replay"){auto name=p.name();p.end();print(journal.replay(name)?"replay confirmed":"replay mismatch");}
        else if(cmd=="analyze"){p.end();print("rules="+std::to_string(e.rules.size())+" shadowed="+std::to_string(shadowed_rules(e)));}
        else if(cmd=="profile"){p.end();print("nodes="+std::to_string(a.live())+" node_slots="+std::to_string(a.nodes.size())+" collections="+std::to_string(a.collections)+" minor="+std::to_string(a.minor_collections)+" traces="+std::to_string(e.trace_compiled)+" trace_hits="+std::to_string(e.trace_hits)+" trace_steps="+std::to_string(e.trace_steps)+" trace_native_calls="+std::to_string(e.trace_native_calls));print(f.summary());}
        else return false;
        return true;
    }
};
