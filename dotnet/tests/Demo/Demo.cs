using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using CitizenFX.Core;
using CitizenFX.Core.Native;

namespace CsDemo
{
    public class Demo : BaseScript
    {
        private int ticks;
        private bool told;

        public Demo()
        {
            Debug.WriteLine($"cs started in {API.GetCurrentResourceName()}");
            EventHandlers["csdemo:ping"] += new Action<string, int>((s, n) =>
            {
                Debug.WriteLine($"cs got ping {s} {n}");
                TriggerEvent("csdemo:pong", s, n * 2);
            });
            int zone = API.CreateColshapeRectangle(1f, 2f, 3f, 4f, 8f, 0.5f), yard = API.CreateColshapePolygon(0f, 5f, new[] { 0f, 0f, 9f, 0f, 9f, 9f });
            float x = 0, y = 0, z = 0, width = 0, depth = 0, heading = 0;
            bool found = API.GetColshapeRectangleData(zone, ref x, ref y, ref z, ref width, ref depth, ref heading);
            Debug.WriteLine($"cs zone {zone} {yard} {found} {x} {y} {z} {width} {depth} {heading} {API.IsColshapeCircle(zone)} {API.IsPointInsideColshape(yard, 8f, 1f, 2f)} {API.CreateColshapeSphere(1f, 2f, 3f, 0f)}");
            EventHandlers["onColshapeEnter"] += new Action<int, int>((entity, shape) => Debug.WriteLine($"cs entered {entity} {shape}"));
            Exports.Add("csTriple", new Func<int, int>(x => x * 3));
            Exports.Add("csLater", new Func<int, Task<int>>(async x =>
            {
                await Delay(30);
                return x + 1;
            }));
            API.RegisterCommand("cscmd2", new Action<int, List<object>, string>((source, args, raw) =>
                Debug.WriteLine($"cscmd2 {source} {string.Join(",", args)} {raw}")), false);
            API.SetResourceKvp("csk", "csv");
            Debug.WriteLine($"kvp {API.GetResourceKvpString("csk")}");
            GlobalState.Set("fromcs", "hello", true);
            Debug.WriteLine($"state {GlobalState["fromcs"]}");
            API.RegisterCommand("csents", new Action<int, List<object>, string>((source, args, raw) =>
            {
                int ped = API.GetPlayerPed("7"), car = API.GetVehiclePedIsIn(ped, false);
                Debug.WriteLine($"cs ped {API.GetEntityType(ped)} {API.IsPedAPlayer(ped)} {API.GetEntityHealth(ped)} {API.GetEntityHeading(ped)} {API.GetSelectedPedWeapon(ped):X8} car {car} {API.GetVehiclePedIsIn(ped, true)}");
                Debug.WriteLine($"cs car {API.GetEntityType(car)} {API.GetPedInVehicleSeat(car, -1)} {API.GetPedInVehicleSeat(car, 0)} {API.NetworkGetEntityOwner(car)} {API.GetEntityModel(car):X8} {Function.Call<ulong>(Hash.GET_ENTITY_MODEL, car):X16}");
            }), false);
            Debug.Write("in ");
            Debug.Write("parts");
            Debug.WriteLine();
        }

        [EventHandler("csdemo:fromLua")]
        private void FromLua(dynamic data, CallbackDelegate cb)
        {
            Debug.WriteLine($"cs got map {data.name} {data.list.Count} {data.list[1]}");
            cb("answer from cs");
        }

        [EventHandler("csdemo:net")]
        private void Net([FromSource] Player player, string what)
        {
            Debug.WriteLine($"net from {player?.Handle} {player?.Name}: {what}");
            player?.TriggerEvent("csdemo:reply", what.ToUpperInvariant());
        }

        [EventHandler("csdemo:boom")]
        private void Boom() => throw new InvalidOperationException("kaboom from cs");

        [EventHandler("csdemo:callLua")]
        private async void CallLua()
        {
            int d = (int)Exports["csdemo"].luaDouble(21);
            Vector3 v = (Vector3)Exports["csdemo"].luaVec();
            Debug.WriteLine($"lua export {d} vec {v.X} {v.Y} {v.Z}");
            object later = await Exports["csdemo"].csLater(1);
            Debug.WriteLine($"own async export {later}");
        }

        [Command("cscmd")]
        private void Cmd(int source, List<object> args, string raw) => Debug.WriteLine($"cscmd {source} {args.Count} {raw}");

        [Tick]
        private async Task OnTick()
        {
            ticks++;
            if (ticks < 5 || told) return;
            told = true;
            await Delay(20);
            Debug.WriteLine($"ticked {ticks >= 5} after a delay");
        }
    }
}
