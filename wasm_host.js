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
    function parseFloatStrict(s){if(!/^[+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?$/.test(s))throw Error("float literal");const n=Number(s);if(!Number.isFinite(n)||(n===0&&/[1-9]/.test(s.split(/[eE]/)[0])))throw Error("float range");return n;}
    function canonicalFloat(n){if(n===0)return "0";const exponent=Number(n.toExponential().split("e")[1]);let value=(exponent < -4 || exponent >= 17)?n.toExponential(16):n.toFixed(Math.max(0,16-exponent));let [m,e]=value.split("e");if(m.includes("."))m=m.replace(/0+$/,"").replace(/\.$/,"");if(e===undefined)return m;const x=Number(e);return m+"e"+(x<0?"-":"+")+String(Math.abs(x)).padStart(2,"0");}
    function canonical(s){if(s.startsWith("I64.")){let t=s.slice(4);if(!/^[+-]?[0-9]+$/.test(t))throw Error("integer literal");let n=BigInt(t);if(n<-(1n<<63n)||n>(1n<<63n)-1n)throw Error("integer range");return "I64."+n;}if(s.startsWith("F64."))return "F64."+canonicalFloat(parseFloatStrict(s.slice(4)));if(s.startsWith("B1.")&&s!=="B1.true"&&s!=="B1.false")throw Error("boolean literal");return s;}

    function make(tag,children){if(children.length&&/^(I64|F64|B1)\./.test(labels[tag]))throw Error("packed scalar children");if(nodes.length>=1000000)throw Error("arena budget");nodes.push({tag,children});return nodes.length-1;}
    function eq(a,b,d=0){if(d>512)throw Error("depth");if(a===b)return true;const x=nodes[a],y=nodes[b];return x.tag===y.tag&&x.children.length===y.children.length&&x.children.every((c,i)=>eq(c,y.children[i],d+1));}
    const host={test:(id,tag,n)=>+(nodes[id].tag===tag&&nodes[id].children.length===n),child:(id,i)=>nodes[id].children[i],equal:(a,b)=>+eq(a,b),build:(tag,n,...children)=>make(tag,children.slice(0,n))};
    const inst=await WebAssembly.instantiate(mod,{exa:host});
    function parse(s){let p=0;const ws=()=>{while(/\s/.test(s[p]||""))p++;};function rec(d){if(d>64)throw Error("depth");ws();const m=/^[\w.\-+]+/.exec(s.slice(p));if(!m)throw Error("expected tag");p+=m[0].length;const label=canonical(m[0]);let tag=names.get(label);if(tag===undefined){tag=labels.length;labels.push(label);names.set(label,tag);}const args=[];ws();if(s[p]==="("){p++;ws();if(s[p]!==")")for(;;){if(args.length===4)throw Error("arity");args.push(rec(d+1));ws();if(s[p]!==",")break;p++;}if(s[p++]!==")")throw Error("expected )");}return make(tag,args);}let id=rec(0);ws();if(p!==s.length)throw Error("trailing input");return id;}
    const typed=WebAssembly.Module.customSections(mod,"exa.typed").length===1;
    function atom(name){name=canonical(name);let id=names.get(name);if(id===undefined){id=labels.length;labels.push(name);names.set(name,id);}return make(id,[]);}
    function compute(id){
        const n=nodes[id];if(n.children.length!==3)return -1;
        if(labels[n.tag]==="Gate"){
            const c=nodes[n.children[0]],tag=labels[c.tag];
            let b=tag==="B1.true"&&!c.children.length?true:tag==="B1.false"&&!c.children.length?false:undefined;
            if(tag==="Bool"&&c.children.length===1){const v=nodes[c.children[0]];if(!v.children.length){if(labels[v.tag]==="true")b=true;if(labels[v.tag]==="false")b=false;}}
            return b===undefined?-1:n.children[b?1:2];
        }
        if(labels[n.tag]!=="Compute"||nodes[n.children[0]].children.length)return -1;
        const [opid,xid,yid]=n.children,op=labels[nodes[opid].tag],x=nodes[xid],y=nodes[yid],a=labels[x.tag],b=labels[y.tag];
        const scalar=t=>/^(Int|Float|Bool)$|^(I64|F64|B1)\./.test(t);
        if(!scalar(a)||!scalar(b))return -1;
        const packed=a.includes("."), type=packed?a.split(".")[0]:a, other=packed?b.split(".")[0]:b;
        if(type!==other||(!packed&&(x.children.length!==1||y.children.length!==1)))throw Error("typed operand mismatch");
        if(!packed&&(nodes[x.children[0]].children.length||nodes[y.children[0]].children.length))return -1;
        const l=packed?a.slice(a.indexOf(".")+1):labels[nodes[x.children[0]].tag],r=packed?b.slice(b.indexOf(".")+1):labels[nodes[y.children[0]].tag];
        function val(t,v){if(packed)return atom(t+"."+v);let tag=names.get(t);if(tag===undefined){tag=labels.length;labels.push(t);names.set(t,tag);}return make(tag,[atom(String(v))]);}
        const bool=v=>val(packed?"B1":"Bool",String(v));
        if(type==="I64"||type==="Int"){
            if(!/^[+-]?[0-9]+$/.test(l)||!/^[+-]?[0-9]+$/.test(r))throw Error("integer literal");const i=BigInt(l),j=BigInt(r),min=-(1n<<63n),max=(1n<<63n)-1n;
            if(i<min||i>max||j<min||j>max)throw Error("integer range");if(op==="eq")return bool(i===j);if(op==="ne")return bool(i!==j);if(op==="lt")return bool(i<j);if(op==="le")return bool(i<=j);if(op==="gt")return bool(i>j);if(op==="ge")return bool(i>=j);
            let z;if(op==="add")z=i+j;else if(op==="sub")z=i-j;else if(op==="mul")z=i*j;else if(op==="div")z=i/j;else throw Error("operation");
            if(z<min||z>max)throw Error("overflow");return val(type,String(z));
        }
        if(type==="F64"||type==="Float"){
            const i=parseFloatStrict(l),j=parseFloatStrict(r);if(op==="eq")return bool(i===j);if(op==="ne")return bool(i!==j);if(op==="lt")return bool(i<j);if(op==="le")return bool(i<=j);if(op==="gt")return bool(i>j);if(op==="ge")return bool(i>=j);
            let z;if(op==="add")z=i+j;else if(op==="sub")z=i-j;else if(op==="mul")z=i*j;else if(op==="div")z=i/j;else throw Error("operation");
            if(!Number.isFinite(z))throw Error("nonfinite");return val(type,canonicalFloat(z));
        }
        if(!["true","false"].includes(l)||!["true","false"].includes(r))throw Error("boolean literal");
        const i=l==="true",j=r==="true";if(op==="eq")return bool(i===j);if(op==="ne")return bool(i!==j);if(op==="and")return bool(i&&j);if(op==="or")return bool(i||j);if(op==="xor")return bool(i!==j);throw Error("operation");
    }
    function step(id,d=0){if(d>512)throw Error("depth");let r=inst.exports.rewrite(id);if(r!==-1)return r;if(typed){r=compute(id);if(r!==-1)return r;}const n=nodes[id],gate=typed&&labels[n.tag]==="Gate"&&n.children.length===3;for(let i=0;i<(gate?1:n.children.length);i++){r=step(n.children[i],d+1);if(r!==-1){const c=n.children.slice();c[i]=r;return make(n.tag,c);}}if(gate)throw Error("Gate condition did not resolve to a Boolean");return -1;}
    function show(id,d=0){if(d>512)throw Error("depth");const n=nodes[id];return labels[n.tag]+(n.children.length?"("+n.children.map(c=>show(c,d+1)).join(", ")+")":"");}
    return {run(s){let id=parse(s);for(let i=0;i<=1000;i++){const r=step(id);if(r===-1)return show(id);if(i===1000)break;id=r;}throw Error("rewrite budget exhausted");}};
}
module.exports=load;
if(require.main===module)load(fs.readFileSync(process.argv[2])).then(m=>console.log(m.run(process.argv[3]))).catch(e=>{console.error(e.message);process.exitCode=1;});
