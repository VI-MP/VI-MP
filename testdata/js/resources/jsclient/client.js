console.log('js started');
const ped = PlayerPedId();
console.log('ped ' + ped);
try {
    const c = GetEntityCoords(ped);
    console.log('coords ' + JSON.stringify(c));
} catch (e) {
    console.log('coords failed ' + e);
}
console.log('date ' + new Date(0).toLocaleDateString('de-DE') + ' ' + 'ss'.toUpperCase());
on('jsclient:local', (a) => console.log('local event got ' + a));
emit('jsclient:local', 'self');
onNet('jsclient:reply', (t) => console.log('server replied: ' + t));
emitNet('jsclient:hello', 'from js');
let ticks = 0;
setTick(() => { ticks++; });
setTimeout(() => console.log('timer fired, ticks ' + (ticks > 0)), 2000);
let beats = 0;
setInterval(() => console.log('alive ' + (++beats)), 10000);
RegisterCommand('jsping', (src, args) => console.log('command jsping ' + args.join(',')), false);
ExecuteCommand('jsping a b');
(async () => {
    await new Promise((r) => setTimeout(r, 500));
    console.log('async ok');
})();
