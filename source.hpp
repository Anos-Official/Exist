#pragma once
// EXA source reader: legacy newline statements and structured blocks share
// one instruction stream, preserving source locations for diagnostics.
struct SourceInstruction {
    enum class Op {Plain,Route,Until,Jump};
    std::string text;size_t line;Op op=Op::Plain;std::ptrdiff_t jump=0;
};
class SourceReader {
    static constexpr size_t LIMIT=100000,MAX_SOURCE=8*1024*1024,MAX_EXPANDED=32*1024*1024;
    struct Token{std::string text;size_t line;char kind;};
    std::vector<Token> tokens;
    size_t pos=0;
    [[noreturn]] static void fail(size_t line,const std::string& why){throw std::runtime_error("line "+std::to_string(line)+": "+why);}
    static std::string strip(const std::string& value){
        auto first=value.find_first_not_of(" \t\r\n");if(first==std::string::npos)return {};
        return value.substr(first,value.find_last_not_of(" \t\r\n")-first+1);
    }
    static bool identifier(const std::string& name){
        if(name.empty()||!(std::isalpha(static_cast<unsigned char>(name[0]))||name[0]=='_'))return false;
        for(char c:name)if(!(std::isalnum(static_cast<unsigned char>(c))||c=='_'))return false;
        return true;
    }
    static bool continuation(const std::string& x){
        return (!x.empty()&&x.back()=='=')||(x.size()>=2&&x.compare(x.size()-2,2,"=>")==0);
    }
    void lex(std::istream& in){
        std::string pending;size_t line=1,start=1,bytes=0;bool quoted=false,escaped=false,comment=false;
        std::vector<char> delimiters;
        auto flush=[&](){auto s=strip(pending);if(!s.empty()){if(tokens.size()>=LIMIT)fail(start,"source token budget");tokens.push_back({std::move(s),start,'s'});}pending.clear();};
        auto add=[&](char c){if(pending.empty()&&!std::isspace(static_cast<unsigned char>(c)))start=line;pending+=c;};
        char c;
        while(in.get(c)){
            if(++bytes>MAX_SOURCE)fail(line,"source byte budget");
            if(comment){if(c!='\n')continue;comment=false;}
            if(quoted){add(c);if(escaped)escaped=false;else if(c=='\\')escaped=true;else if(c=='"')quoted=false;
                if(c=='\n')fail(line,"quoted string must end on the same line");
                continue;}
            if(c=='#'){comment=true;continue;}
            if(c=='"'){quoted=true;add(c);continue;}
            if(c=='('||c=='['){delimiters.push_back(c);add(c);continue;}
            if(c==')'||c==']'){
                if(delimiters.empty()||(c==')'?delimiters.back()!='(':delimiters.back()!='['))fail(line,"unbalanced delimiter");
                delimiters.pop_back();add(c);continue;
            }
            if((c=='{'||c=='}'||c==';')&&!delimiters.empty())fail(line,"unexpected structural punctuation inside expression");
            if(delimiters.empty()&&(c=='{'||c=='}'||c==';')){
                flush();if(c!=';'){if(tokens.size()>=LIMIT)fail(line,"source token budget");tokens.push_back({{},line,c});}continue;
            }
            if(c=='\n'){
                if(!delimiters.empty()||continuation(strip(pending))){if(!pending.empty())pending+=' ';}
                else flush();
                ++line;continue;
            }
            if(pending.empty()&&std::isspace(static_cast<unsigned char>(c)))continue;
            add(c);
        }
        if(quoted||!delimiters.empty())fail(line,"unterminated expression");
        flush();
    }
    void push(std::vector<SourceInstruction>& out,size_t& bytes,SourceInstruction value){
        if(out.size()>=LIMIT||value.text.size()>MAX_EXPANDED-bytes)fail(value.line,"expanded instruction budget");
        bytes+=value.text.size();out.push_back(std::move(value));
    }
    std::vector<SourceInstruction> block(bool nested,bool rules,size_t depth){
        if(depth>16)fail(pos<tokens.size()?tokens[pos].line:1,"block nesting budget");
        std::vector<SourceInstruction> out;size_t bytes=0;
        while(pos<tokens.size()){
            auto token=tokens[pos++];
            if(token.kind=='}'){if(!nested)fail(token.line,"unexpected }");return out;}
            if(token.kind!='s')fail(token.line,"expected instruction before {");
            bool has_block=pos<tokens.size()&&tokens[pos].kind=='{';
            if(has_block){
                if(rules)fail(token.line,"nested block inside rules");
                ++pos;std::istringstream header(token.text);std::string keyword,arg,extra;header>>keyword;
                size_t repeat=1;bool rule_block=false;bool route=false,until=false;
                if(keyword=="program"){
                    if(!(header>>arg)||!identifier(arg)||(header>>extra))fail(token.line,"expected program NAME");
                    if(depth)fail(token.line,"program block must be top-level");
                }else if(keyword=="rules"){
                    if(header>>extra)fail(token.line,"expected rules");
                    rule_block=true;
                }else if(keyword=="repeat"){
                    if(!(header>>arg)||(header>>extra)||arg.empty()||arg.find_first_not_of("0123456789")!=std::string::npos)fail(token.line,"expected repeat COUNT");
                    try{size_t used=0;auto value=std::stoull(arg,&used);if(value>LIMIT||used!=arg.size())fail(token.line,"repeat count out of range");repeat=static_cast<size_t>(value);}catch(...){fail(token.line,"repeat count out of range");}
                }else if(keyword=="route"||keyword=="until"){
                    route=keyword=="route";until=!route;
                    if(!(header>>arg))fail(token.line,"missing condition");
                }else fail(token.line,"unknown block "+keyword);
                auto body=block(true,rule_block,depth+1);
                if(route||until){
                    using Op=SourceInstruction::Op;
                    size_t start=out.size();
                    push(out,bytes,{token.text,token.line,route?Op::Route:Op::Until,0});
                    for(auto& instruction:body)push(out,bytes,std::move(instruction));
                    if(until){
                        // Relative jumps stay valid when a surrounding repeat is expanded.
                        push(out,bytes,{"",token.line,Op::Jump,-static_cast<std::ptrdiff_t>(out.size()-start)});
                        out[start].jump=static_cast<std::ptrdiff_t>(out.size()-start);
                    }else if(pos+1<tokens.size()&&tokens[pos].kind=='s'&&tokens[pos].text=="otherwise"&&tokens[pos+1].kind=='{'){
                        size_t skip=out.size();push(out,bytes,{"",token.line,Op::Jump,0});
                        out[start].jump=static_cast<std::ptrdiff_t>(out.size()-start);
                        pos+=2;auto alternative=block(true,false,depth+1);
                        for(auto& instruction:alternative)push(out,bytes,std::move(instruction));
                        out[skip].jump=static_cast<std::ptrdiff_t>(out.size()-skip);
                    }else out[start].jump=static_cast<std::ptrdiff_t>(out.size()-start);
                    continue;
                }
                if(body.size()&&repeat>(LIMIT-out.size())/body.size())fail(token.line,"expanded instruction budget");
                if(!body.empty())for(size_t i=0;i<repeat;++i)for(const auto& instruction:body)push(out,bytes,instruction);
            }else{
                if(token.text=="otherwise"||token.text.rfind("route ",0)==0||token.text.rfind("until ",0)==0)fail(token.line,"control statement requires a block");
                if(rules){std::istringstream first(token.text);std::string word;first>>word;if(word!="rule")token.text="rule "+token.text;}
                push(out,bytes,{std::move(token.text),token.line});
            }
        }
        if(nested)fail(tokens.empty()?1:tokens.back().line,"missing }");
        return out;
    }
public:
    explicit SourceReader(std::istream& source){lex(source);}
    std::vector<SourceInstruction> read(){return block(false,false,0);}
};
