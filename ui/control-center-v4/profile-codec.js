/* Pure versioned appearance-preference codec. No game settings or credentials. */
(function(root){root.NXProfile=(function profileCodec(){
 const defaults=Object.freeze({accent:"emerald",density:"compact",navigation:"rail",scale:100,reducedMotion:false,help:true});
 const keys=Object.keys(defaults);
 function validate(input){
  if(!input||typeof input!=="object"||Array.isArray(input)||Object.keys(input).length!==keys.length||!keys.every(k=>Object.prototype.hasOwnProperty.call(input,k)))throw Error("Invalid preference schema");
  if(!["emerald","ice","violet","amber"].includes(input.accent)||!["compact","comfortable"].includes(input.density)||!["rail","top"].includes(input.navigation)||![90,100,110,120].includes(input.scale)||typeof input.reducedMotion!=="boolean"||typeof input.help!=="boolean")throw Error("Unsupported preference value");
  return Object.fromEntries(keys.map(k=>[k,input[k]]));
 }
 function encode(settings){return "NX4."+encodeURIComponent(JSON.stringify({v:1,settings:validate(settings)}));}
 function decode(code){
  if(typeof code!=="string"||code.length>4096||!code.startsWith("NX4."))throw Error("Invalid NX4 code");
  let payload;try{payload=JSON.parse(decodeURIComponent(code.slice(4)))}catch{throw Error("Malformed profile code")}
  if(!payload||payload.v!==1||Object.keys(payload).length!==2||!Object.prototype.hasOwnProperty.call(payload,"settings"))throw Error("Unsupported profile version");
  return validate(payload.settings);
 }
 return {defaults,validate,encode,decode};
})();})(typeof window!=='undefined'?window:globalThis);
