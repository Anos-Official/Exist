// Host for compiled EXA wasm32 rewrite modules. No rule interpreter.
"use strict";
const fs = require("fs");
async function load(bytes) {
    const mod = await WebAssembly.compile(bytes);
    const sections = WebAssembly.Module.customSections(mod, "exa.symbols");
    if (sections.length !== 1) throw Error("missing EXA symbol table");
    const raw = new Uint8Array(sections[0]); let pos = 0;
    function uleb() { let n=0,shift=0; for (;;) { if(pos>=raw.length||shift>28)throw Error("symbol table");const b=raw[pos++];n+=(b&127)*2**shift;if(!(b&128))return n;shift+=7; } }
    const num=uleb(), labels=[];
    for(let i=0;i<num;i++){const n=uleb();if(n>raw.length-pos)throw Error("symbol table");labels.push(new TextDecoder().decode(raw.subarray(pos,pos+n)));pos+=n;}
    const names=new Map(labels.map((s,i)=>[s,i])), nodes=[];
    function make(tag,children){if(nodes.length>=1000000)throw Error("arena budget");nodes.push({tag,children});return nodes.length-1;}
    function eq(a,b,d=0){if(d>512)throw Error("depth");if(a===b)return true;const x=nodes[a],y=nodes[b];return x.tag===y.tag&&x.children.length===y.children.length&&x.children.every((c,i)=>eq(c,y.children[i],d+1));}
    const host={test:(id,tag,n)=>+(nodes[id].tag===tag&&nodes[id].children.length===n),child:(id,i)=>nodes[id].children[i],equal:(a,b)=>+eq(a,b),build:(tag,n,...children)=>make(tag,children.slice(0,n))};
    const inst=await WebAssembly.instantiate(mod,{exa:host});
    function parse(s){let p=0;const ws=()=>{while(/\s/.test(s[p]||""))p++;};function rec(d){if(d>64)throw Error("depth");ws();const m=/^[\w.\-]+/.exec(s.slice(p));if(!m)throw Error("expected tag");p+=m[0].length;let tag=names.get(m[0]);if(tag===undefined){tag=labels.length;labels.push(m[0]);names.set(m[0],tag);}const args=[];ws();if(s[p]==="("){p++;ws();if(s[p]!==")")for(;;){if(args.length===4)throw Error("arity");args.push(rec(d+1));ws();if(s[p]!==",")break;p++;}if(s[p++]!==")")throw Error("expected )");}return make(tag,args);}let id=rec(0);ws();if(p!==s.length)throw Error("trailing input");return id;}
    function step(id,d=0){if(d>512)throw Error("depth");let r=inst.exports.rewrite(id);if(r!==-1)return r;const n=nodes[id];for(let i=0;i<n.children.length;i++){r=step(n.children[i],d+1);if(r!==-1){const c=n.children.slice();c[i]=r;return make(n.tag,c);}}return -1;}
    function show(id,d=0){if(d>512)throw Error("depth");const n=nodes[id];return labels[n.tag]+(n.children.length?"("+n.children.map(c=>show(c,d+1)).join(", ")+")":"");}
    return {run(s){let id=parse(s);for(let i=0;i<1000;i++){const r=step(id);if(r===-1)return show(id);id=r;}throw Error("rewrite budget exhausted");}};
}
module.exports=load;
if(require.main===module)load(fs.readFileSync(process.argv[2])).then(m=>console.log(m.run(process.argv[3]))).catch(e=>{console.error(e.message);process.exitCode=1;});
