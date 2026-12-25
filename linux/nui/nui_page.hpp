// SPDX-License-Identifier: GPL-3.0-or-later
// The two scripts the page helper puts in front of every page: the root page that holds one iframe per resource page
// and the shim each resource page gets. They are the Windows helper's (cli/src/nui.rs, ROOT and SHIM) with the
// transport changed (the host reads `window.webkit.messageHandlers.vimp`, not `window.ipc`), the page addresses
// vnui://cfx-nui-<resource>/ in place of https://cfx-nui-<resource>/, and the origin checks that WebView2 needed
// left out: a message is matched to its page by the window it came from.
#pragma once

namespace vimp_nui {

inline constexpr const char *kRootHtml = R"NUIJS(<!doctype html><html><head><meta charset="utf-8"><link rel="icon" href="data:,"><style>
html,body{margin:0;width:100%;height:100%;overflow:hidden;background:transparent}
iframe{position:fixed;inset:0;width:100%;height:100%;border:0;background:transparent;pointer-events:none;z-index:1}
iframe.focus{pointer-events:auto;z-index:1000000}
iframe.personal{z-index:0;pointer-events:none}iframe.personal.hide{visibility:hidden}
</style></head><body><script>
const frames={},calls={};let next=1,order=0,focusState={res:'',kb:false,cursor:false};
const deliver=(fr,d)=>{try{fr.el.contentWindow.postMessage(d,'*')}catch(e){}};
const applyFrameFocus=fr=>{const on=fr.res===focusState.res&&(focusState.kb||focusState.cursor);
 fr.el.classList.toggle('focus',on&&focusState.cursor);fr.el.style.zIndex=on?'1000000':String(fr.z);
 if(on&&focusState.kb&&fr.ready){fr.el.focus();try{fr.el.contentWindow.focus()}catch(e){}}};
const markReady=fr=>{if(fr.ready)return;fr.ready=true;for(const m of fr.q)deliver(fr,m);fr.q.length=0;applyFrameFocus(fr)};
window.__vimpPage=(res,url,origin)=>{__vimpDrop(res);const el=document.createElement('iframe');
 el.setAttribute('allowtransparency','true');el.setAttribute('allow','clipboard-read; clipboard-write; autoplay');
 const fr={res,el,origin:origin||new URL(url,location.href).origin,ready:false,q:[],z:++order};
 frames[res]=fr;el.style.zIndex=String(fr.z);
 el.onload=()=>markReady(fr);
 el.src=url;document.body.appendChild(el)};
window.__vimpDrop=res=>{const fr=frames[res];if(fr){fr.el.remove();delete frames[res]}
 for(const id in calls){if(calls[id].res===res)delete calls[id]}
 if(focusState.res===res)focusState={res:'',kb:false,cursor:false}};
window.__vimpMsg=(res,data)=>{const fr=frames[res];if(!fr)return;
 if(fr.ready)deliver(fr,data);else{if(fr.q.length>=256)fr.q.shift();fr.q.push(data)}};
window.__vimpFocus=(res,kb,cursor)=>{focusState={res:kb||cursor?res:'',kb:!!kb,cursor:!!cursor};
 for(const k in frames){if(frames[k])applyFrameFocus(frames[k])}};
window.__vimpReply=(id,text)=>{const c=calls[id];delete calls[id];if(!c)return;
 const fr=frames[c.res];if(!fr)return;
 deliver(fr,{__vimpReply:1,id:c.localId,text:text==null||text===''?'{}':String(text)})};
window.addEventListener('message',e=>{const d=e.data;if(!d||typeof d!=='object')return;
 let owner=null;for(const k in frames){const f=frames[k];if(f&&f.el.contentWindow===e.source){owner=f;break}}
 if(!owner)return;
 if(d.__vimpFrameReady===1){markReady(owner);
 }else if(d.__vimpCall===1){const localId=Number(d.id);if(!Number.isFinite(localId))return;
  const ipcId=next++;calls[ipcId]={res:owner.res,localId};
  const target=typeof d.res==='string'&&d.res?d.res:owner.res;
  const name=typeof d.name==='string'?d.name:'';
  const body=d.body==null?'{}':String(d.body);
  window.webkit.messageHandlers.vimp.postMessage({t:'call',id:ipcId,res:target,name,body});
 }else if(d.__vimpOpenUrl===1&&typeof d.url==='string'){
  window.webkit.messageHandlers.vimp.postMessage({t:'open_url',url:d.url});
 }else if(d.__vimpConsole===1&&typeof d.msg==='string'){
  window.webkit.messageHandlers.vimp.postMessage({t:'console',res:owner.res,lv:d.lv===2?2:d.lv===1?1:0,msg:d.msg.slice(0,512)});
 }else if(d.__vimpLog===1&&typeof d.msg==='string'){
  const m={t:'log',res:owner.res,msg:d.msg.slice(0,512)};if(typeof d.stack==='string')m.stack=d.stack.slice(0,2048);
  window.webkit.messageHandlers.vimp.postMessage(m);
 }});
const mine={};
window.__vimpPPage=(name,url)=>{__vimpPDrop(name);const el=document.createElement('iframe');el.className='personal';
 el.setAttribute('sandbox','allow-scripts');el.setAttribute('allowtransparency','true');el.setAttribute('tabindex','-1');
 el.setAttribute('referrerpolicy','no-referrer');const fr={el,ready:false,last:null};mine[name]=fr;
 el.onload=()=>{fr.ready=true;if(fr.last)el.contentWindow.postMessage(fr.last,'*')};el.src=url;document.body.prepend(el)};
window.__vimpPDrop=name=>{const fr=mine[name];if(fr){fr.el.remove();delete mine[name]}};
window.__vimpPMsg=(name,data)=>{const fr=mine[name];if(!fr)return;fr.el.classList.toggle('hide',!!(data&&data.paused));
 if(fr.ready)fr.el.contentWindow.postMessage(data,'*');else fr.last=data};
window.webkit.messageHandlers.vimp.postMessage({t:'root_ready'});
</script></body></html>)NUIJS";

inline constexpr const char *kShimJs = R"NUIJS((function(){var R=__RES__,RL=R.toLowerCase(),P=window.parent,RO='*',pend={},seq=1;
window.GetParentResourceName=function(){return R};
window.invokeNative=function(t,a){if(t==='openUrl'&&typeof a==='string')P.postMessage({__vimpOpenUrl:1,url:a},RO)};
window.addEventListener('message',function(e){
 if(e.source===P&&e.data&&e.data.__vimpReply===1){
  var fn=pend[e.data.id];delete pend[e.data.id];if(fn)fn(e.data.text);e.stopImmediatePropagation();return}},true);
function sigReady(){setTimeout(function(){try{P.postMessage({__vimpFrameReady:1},RO)}catch(e){}},0)}
if(document.readyState==='loading')document.addEventListener('DOMContentLoaded',sigReady,{once:true});else sigReady();
function post(res,name,body){return new Promise(function(ok){var id=seq++;pend[id]=ok;
 P.postMessage({__vimpCall:1,id:id,res:res,name:name,body:body==null?'{}':String(body)},RO)})}
var logN=0,logT=Date.now();
function sendLog(m,stack){try{var now=Date.now();if(now-logT>2000){logT=now;logN=0}if(++logN>10)return;
 var o={__vimpLog:1,msg:String(m).slice(0,512)};if(stack!==undefined)o.stack=String(stack).slice(0,2048);P.postMessage(o,RO)}catch(e){}}
window.addEventListener('error',function(e){sendLog((e.message||'error')+(e.filename?' @ '+e.filename+':'+e.lineno:''),e.error&&e.error.stack||'')});
window.addEventListener('unhandledrejection',function(e){var r=e.reason;sendLog('unhandled rejection: '+(r&&r.stack||r&&r.message||r),r&&r.stack||'')});
(function(){var cn=0,ct=Date.now();function say(lv,args){try{var now=Date.now();if(now-ct>2000){ct=now;cn=0}if(++cn>30)return;var a=[];
 for(var i=0;i<args.length;i++){var x=args[i];a.push(typeof x==='string'?x:(x&&x.message)||(function(){try{return JSON.stringify(x)}catch(e){return String(x)}})())}
 P.postMessage({__vimpConsole:1,lv:lv,msg:a.join(' ').slice(0,512)},RO)}catch(e){}}
[['log',0],['info',0],['debug',0],['warn',1],['error',2]].forEach(function(p){var f=console[p[0]];console[p[0]]=function(){say(p[1],arguments);if(f)return f.apply(console,arguments)}})})();
var CE=console.error;if(CE)console.error=function(){try{var a=[];for(var i=0;i<arguments.length;i++)a.push(typeof arguments[i]==='string'?arguments[i]:(arguments[i]&&arguments[i].message)||String(arguments[i]));sendLog(a.join(' '))}catch(e){}return CE.apply(console,arguments)};
function rw(u){if(typeof u!=='string')return u;var m=u.match(/^nui:\/\/([A-Za-z0-9_-]+)\/(.*)$/i);
 return m?'vnui://cfx-nui-'+m[1].toLowerCase()+'/'+m[2]:u}
function rwCss(v){return typeof v==='string'&&/nui:\/\//i.test(v)?v.replace(/nui:\/\/([A-Za-z0-9_-]+)\//gi,function(_,h){return'vnui://cfx-nui-'+h.toLowerCase()+'/'}):v}
function cb(u,m){try{u=rw(String(u));var x=new URL(u,location.href);var h=x.hostname.toLowerCase(),p=x.protocol;
 if(p!=='https:'&&p!=='http:'&&p!=='vnui:')return null;
 var cfx=h.indexOf('cfx-nui-')===0;
 var meth=String(m||'GET').toUpperCase();
 if(cfx){if(meth==='GET'||meth==='HEAD'||meth==='OPTIONS')return null;h=h.slice(8)}
 else if(h.indexOf('.')>=0||h==='localhost')return null;
 var name=decodeURIComponent(x.pathname.replace(/^\//,''));if(!name)return null;
 return[h===RL?R:h,name]}catch(e){}return null}
function readBody(b){if(b==null)return Promise.resolve('{}');
 if(typeof b==='string')return Promise.resolve(b);
 if(typeof URLSearchParams!=='undefined'&&b instanceof URLSearchParams)return Promise.resolve(b.toString());
 if(typeof FormData!=='undefined'&&b instanceof FormData){var o={};b.forEach(function(v,k){o[k]=v});return Promise.resolve(JSON.stringify(o))}
 if(typeof Blob!=='undefined'&&b instanceof Blob)return b.text();
 if(typeof ArrayBuffer!=='undefined'&&(b instanceof ArrayBuffer||ArrayBuffer.isView(b))){try{return Promise.resolve(new TextDecoder().decode(b))}catch(e){}}
 return Promise.resolve(String(b))}
function resp(t){if(t==null||t==='')t='{}';return new Response(t,{status:200,headers:{'Content-Type':'application/json; charset=UTF-8'}})}
var F=window.fetch;window.fetch=function(u,o){
 var isReq=u&&typeof u==='object'&&typeof u.url==='string';
 var url=rw(isReq?u.url:typeof u==='string'?u:String(u));
 var meth=(o&&o.method)||(isReq&&u.method)||'GET';
 var c=cb(url,meth);
 if(!c){if(isReq){if(url!==u.url)return F.call(this,new Request(url,u),o);return F.apply(this,arguments)}
  return F.call(this,url,o)}
 var sig=(o&&o.signal)||(isReq&&u.signal);
 if(sig&&sig.aborted)return Promise.reject(new DOMException('The operation was aborted.','AbortError'));
 var bp=(o&&o.body!=null)?readBody(o.body):(isReq&&meth.toUpperCase()!=='GET'&&meth.toUpperCase()!=='HEAD'?u.clone().text().then(function(t){return t||'{}'}):Promise.resolve('{}'));
 return bp.then(function(b){return post(c[0],c[1],b)}).then(resp)};
var X=window.XMLHttpRequest.prototype,O=X.open,S=X.send,H=X.setRequestHeader;
X.open=function(m,u){this.__vm=m||'GET';var ru=rw(typeof u==='string'?u:String(u));this.__vu=ru;this.__v=cb(ru,this.__vm);
 if(!this.__v){var a=Array.prototype.slice.call(arguments);a[1]=ru;return O.apply(this,a)}};
X.setRequestHeader=function(){if(!this.__v)return H.apply(this,arguments)};
X.send=function(b){var t=this;if(!t.__v)return S.apply(t,arguments);
 readBody(b).then(function(body){return post(t.__v[0],t.__v[1],body)}).then(function(r){
  var rt=t.responseType||'',rv=r;
  if(rt==='json'){try{rv=JSON.parse(r)}catch(e){rv=null}}
  else if(rt==='arraybuffer'){try{rv=new TextEncoder().encode(r).buffer}catch(e){}}
  else if(rt==='blob'){rv=new Blob([r],{type:'application/json; charset=UTF-8'})}
  Object.defineProperty(t,'readyState',{value:4,configurable:true});
  Object.defineProperty(t,'status',{value:200,configurable:true});
  Object.defineProperty(t,'statusText',{value:'OK',configurable:true});
  Object.defineProperty(t,'response',{value:rv,configurable:true});
  Object.defineProperty(t,'responseURL',{value:t.__vu||'',configurable:true});
  if(rt===''||rt==='text')Object.defineProperty(t,'responseText',{value:r,configurable:true});
  t.getResponseHeader=function(k){return String(k).toLowerCase()==='content-type'?'application/json; charset=UTF-8':null};
  t.getAllResponseHeaders=function(){return'content-type: application/json; charset=UTF-8\r\n'};
  ['readystatechange','load','loadend'].forEach(function(ev){t.dispatchEvent(new Event(ev))})})};
function wrapProp(C,k,fn){try{var d=Object.getOwnPropertyDescriptor(C.prototype,k);if(!d||!d.set)return;
 Object.defineProperty(C.prototype,k,{configurable:true,enumerable:d.enumerable,get:d.get,set:function(v){d.set.call(this,fn(v))}})}catch(e){}}
[window.HTMLImageElement,window.HTMLMediaElement,window.HTMLScriptElement,window.HTMLSourceElement,window.HTMLIFrameElement].forEach(function(c){if(c)wrapProp(c,'src',rw)});
if(window.HTMLLinkElement)wrapProp(window.HTMLLinkElement,'href',rw);
if(window.Audio){var OA=window.Audio;window.Audio=function(u){return u===undefined?new OA():new OA(rw(u))};window.Audio.prototype=OA.prototype}
var SA=Element.prototype.setAttribute;Element.prototype.setAttribute=function(k,v){
 var kl=String(k).toLowerCase();
 if(kl==='src'||kl==='href'||kl==='poster')v=rw(v);else if(kl==='style')v=rwCss(v);
 return SA.call(this,k,v)};
if(window.CSSStyleDeclaration){
 if(CSSStyleDeclaration.prototype.setProperty){var SP=CSSStyleDeclaration.prototype.setProperty;
  CSSStyleDeclaration.prototype.setProperty=function(p,v,pr){return SP.call(this,p,rwCss(v),pr)}}
 wrapProp(CSSStyleDeclaration,'backgroundImage',rwCss);
 wrapProp(CSSStyleDeclaration,'background',rwCss);
}
})();)NUIJS";

}  // namespace vimp_nui
