// Foreign scalar WASM adapters: no imports, memories, tables, start section,
// external effects or capability access. A dedicated worker is terminated on
// deadline; module/argument/result sizes are bounded.
"use strict";
const {Worker,isMainThread,parentPort,workerData}=require("worker_threads");
function validate(bytes){
    if(!(bytes instanceof Uint8Array)||bytes.length<8||bytes.length>65536)throw Error("adapter size");
    let i=8;
    function uleb(){let n=0,shift=0;for(;;){if(i>=bytes.length||shift>28)throw Error("invalid wasm section");const b=bytes[i++];n+=(b&127)*2**shift;if(!(b&128))return n;shift+=7;}}
    while(i<bytes.length){const id=bytes[i++],size=uleb(),end=i+size;if(end>bytes.length)throw Error("invalid wasm section");
        if([2,4,5,8,9,11,12].includes(id))throw Error("adapter capabilities denied");i=end;}
    const m=new WebAssembly.Module(bytes);
    if(WebAssembly.Module.imports(m).length)throw Error("adapter imports denied");
    const exports=WebAssembly.Module.exports(m);
    if(exports.length!==1||exports[0].name!=="transform"||exports[0].kind!=="function")throw Error("adapter must export transform only");
    return m;
}
async function scalarAdapter(bytes,value,timeout=1000){
    if(typeof value!=="bigint"||value<-(1n<<63n)||value>(1n<<63n)-1n||!Number.isInteger(timeout)||timeout<1||timeout>5000)throw Error("adapter argument");
    validate(bytes);
    return new Promise((resolve,reject)=>{
        const worker=new Worker(__filename,{workerData:{bytes,value},resourceLimits:{maxOldGenerationSizeMb:16,stackSizeMb:1}});
        const timer=setTimeout(()=>{worker.terminate();reject(Error("adapter deadline exceeded"));},timeout);
        worker.once("message",msg=>{clearTimeout(timer);worker.terminate();if(msg.error)reject(Error(msg.error));else resolve(msg.value);});
        worker.once("error",e=>{clearTimeout(timer);reject(e);});
        worker.once("exit",code=>{clearTimeout(timer);if(code!==0)reject(Error("adapter worker exit "+code));else reject(Error("adapter exited without result"));});
    });
}
if(isMainThread)module.exports=scalarAdapter;
else{
    try{const inst=new WebAssembly.Instance(validate(workerData.bytes));const result=inst.exports.transform(workerData.value);if(typeof result!=="bigint")throw Error("adapter result must be i64");parentPort.postMessage({value:result});}
    catch(e){parentPort.postMessage({error:e.message});}
}
