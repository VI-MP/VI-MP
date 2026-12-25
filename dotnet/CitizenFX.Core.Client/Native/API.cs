using System;
using System.Collections.Generic;
using CitizenFX.Core;
using Vimp.Runtime;

namespace CitizenFX.Core.Native
{
    public static partial class API
    {
        private static T Get<T>(string name, params object[] args)
        {
            List<object> r = Resource.Current.Call(name, args);
            return r.Count > 0 ? (T)Conv.To(r[0], typeof(T)) : (T)Conv.Default(typeof(T));
        }

        private static void Run(string name, params object[] args) => Resource.Current.Call(name, args);



        // Verified vehicle entry interactions 1 and 2; Boolean remains an opaque option.
        public static bool TaskVehicleEntryInteraction(int ped, int vehicle, int mode, bool option) =>
            Get<bool>("TaskVehicleEntryInteraction", ped, vehicle, mode, option);
        public static bool TaskVehicleStorageInteraction(int ped, int vehicle, uint selector) =>
            selector != 0 && Get<bool>("TaskVehicleStorageInteraction", ped, vehicle, selector);

        public static void TaskWanderWithSpeed(int ped, float magnitude, float option, int flags) =>
            Run("TaskWanderWithSpeed", ped, magnitude, option, flags);
        public static void UpdatePedTaskTravelSpeed(int ped, float magnitude) =>
            Run("UpdatePedTaskTravelSpeed", ped, magnitude);
        /// <summary>Removes an inventory item before starting the task. A false result does not guarantee rollback. Supply four GUID words in script order.</summary>
        public static bool TaskVehicleTransferInventoryItem(int ped, int vehicle, uint selector, int inventoryId,
            uint guid0, uint guid1, uint guid2, uint guid3) =>
            selector != 0 && inventoryId > 0 && (guid0 | guid1) != 0 && (guid2 | guid3) != 0 &&
            Get<bool>("TaskVehicleTransferInventoryItem", ped, vehicle, selector, inventoryId, guid0, guid1, guid2, guid3);

        // Returns the engine status and typed output values, without caller pointers.
        public static uint GetNavmeshRouteDistanceRemaining(int ped, out float distanceRemaining, out bool pathReady)
        {
            distanceRemaining = 0;
            pathReady = false;
            List<object> r = Resource.Current.Call("GetNavmeshRouteDistanceRemaining", ped);
            if (r.Count != 3) return 0;
            distanceRemaining = (float)Conv.To(r[1], typeof(float));
            pathReady = (bool)Conv.To(r[2], typeof(bool));
            return (uint)Conv.To(r[0], typeof(uint));
        }

        // Requests an active lead-and-converse task update for a loaded recorded route.
        public static void UpdateTaskLeadAndConverseData(int ped, uint recordingHash, bool option) =>
            Run("UpdateTaskLeadAndConverseData", ped, recordingHash, option);

        // Starts lead-and-converse with a loaded recorded route and engine-default settings.
        public static void TaskLeadAndConverse(int ped, int otherPed, uint recordingHash, bool option) =>
            Run("TaskLeadAndConverse", ped, otherPed, recordingHash, option);
        // Waypoint recording must already be loaded. Settings use offsets in the native record.
        public static void TaskLeadPedOnWaypointRecording(int ped, int targetPed, uint recording,
            float setting00, float setting04, float setting08, float setting0C, float setting10, bool option14) =>
            Run("TaskLeadPedOnWaypointRecording", ped, targetPed, recording, setting00, setting04, setting08, setting0C, setting10, option14);
        public static void TaskLeadPedOnWaypointRecordingWithSpeed(int ped, int targetPed, uint recording,
            float setting00, float setting04, float setting08, float setting0C, float setting10, bool option14, float magnitude) =>
            Run("TaskLeadPedOnWaypointRecordingWithSpeed", ped, targetPed, recording,
                setting00, setting04, setting08, setting0C, setting10, option14, magnitude);

        // Scenario point handles are mapped into the host's 16-byte reference.
        public static void DeleteScenarioPoint(int scenarioPoint) => Run("DeleteScenarioPoint", scenarioPoint);

        // Gets sampled route position and an engine auxiliary vector; true means the route was found.
        public static bool GetPositionAlongRoute(uint recordingHash, float distance, out Vector3 position, out Vector3 auxiliary)
        {
            position = auxiliary = new Vector3(0, 0, 0);
            List<object> r = Resource.Current.Call("GetPositionAlongRoute", recordingHash, distance);
            if (r.Count != 7 || !(bool)Conv.To(r[0], typeof(bool))) return false;
            position = new Vector3((float)Conv.To(r[1], typeof(float)), (float)Conv.To(r[2], typeof(float)), (float)Conv.To(r[3], typeof(float)));
            auxiliary = new Vector3((float)Conv.To(r[4], typeof(float)), (float)Conv.To(r[5], typeof(float)), (float)Conv.To(r[6], typeof(float)));
            return true;
        }
        public static bool CanStartItemInteraction(int ped, uint interactionKey) => Get<bool>("CanStartItemInteraction", ped, interactionKey);
        public static void PlayEntityScriptedAnim(int ped, uint dictionary, uint clip) =>
            Run("PlayEntityScriptedAnim", ped, dictionary, clip);
        // Requests the engine's nearby vehicle search. Success means a task was submitted.
        public static bool TaskEnterNearestVehicle(int ped) => Get<bool>("TaskEnterNearestVehicle", ped);
        /// <summary>Checks the observed item interaction preset with flag 4 and no bounds.</summary>
        public static bool CheckPedItemInteractionState(int ped) =>
            Get<bool>("CheckPedItemInteractionState", ped);

        /// <summary>Positive bounds are inclusive. Zero disables a bound. Supported flag bits are 2, 4, 8, 16 and 32.</summary>
        public static bool CheckPedItemInteractionState(int ped, float phaseMin, float phaseMax,
            float clipMin, float clipMax, int flags) =>
            Get<bool>("CheckPedItemInteractionState", ped, phaseMin, phaseMax, clipMin, clipMax, flags);
        /// <summary>Requests the item interaction with the supplied item hash and no object or optional flags.</summary>
        public static bool StartPedItemInteractionByHash(int ped, uint itemHash) =>
            itemHash != 0 && Get<bool>("StartPedItemInteractionByHash", ped, itemHash);
        // Loaded recording only, auxiliary block and flags clear. Unknown fields are named by record offset.
        public static void TaskVehicleFollowWaypointRecordingAdvanced(int ped, int vehicle, uint recording,
            int startIndex, int endIndex, int setting0C, int setting10, int setting14, bool option18, bool option19,
            float speed, float setting28, int setting2C, float setting30, int setting34, float setting54, float setting58, int setting5C) =>
            Run("TaskVehicleFollowWaypointRecordingAdvanced", ped, vehicle, recording, startIndex, endIndex, setting0C, setting10, setting14,
                option18, option19, speed, setting28, setting2C, setting30, setting34, setting54, setting58, setting5C);
        // Vehicle-only call. The last two fields are separate from the inline recording settings.
        public static void TaskVehicleFollowWaypointRecordingNoDriver(int vehicle, uint recording,
            int startIndex, int endIndex, int setting0C, int setting10, int setting14, bool option18, bool option19,
            float speed, float setting28, int setting2C, float setting30, int setting34, float setting54, float setting58, int setting5C,
            float extraValue, bool extraOption) =>
            Run("TaskVehicleFollowWaypointRecordingNoDriver", vehicle, recording, startIndex, endIndex, setting0C, setting10, setting14,
                option18, option19, speed, setting28, setting2C, setting30, setting34, setting54, setting58, setting5C, extraValue, extraOption);
        /// <summary>Counts up to 128 attached scenario points. Returns -1 on invalid input or inconsistent output.</summary>
        public static int GetEntityScenarioPointCountUpTo128(int entity) =>
            Get<int>("GetEntityScenarioPointCountUpTo128", entity);
        public static void AppendPedConverseAreaTagList4B8(int ped, uint tagId) =>
            Run("AppendPedConverseAreaTagList4B8", ped, tagId);
        public static void AppendPedConverseVolumeTagList488(int ped, uint tagId) =>
            Run("AppendPedConverseVolumeTagList488", ped, tagId);
        public static void AppendPedConverseAreaTagList4A8(int ped, uint tagId) =>
            Run("AppendPedConverseAreaTagList4A8", ped, tagId);
        public static void AppendPedConverseVolumeTagList478(int ped, uint tagId) =>
            Run("AppendPedConverseVolumeTagList478", ped, tagId);

        // Registers a mapped scenario point/object association with an opaque 32-bit key.
        public static bool RegisterScenarioPointObjectTarget(int scenarioPoint, int objectHandle, int key, bool option) =>
            Get<bool>("RegisterScenarioPointObjectTarget", scenarioPoint, objectHandle, key, option);
        /// <summary>Number of scenario points returned for a script area with default options. Searches at most 4096 candidates. Zero may also mean an unknown area. Returns -1 on host failure.</summary>
        public static int GetScriptAreaScenarioPointCount(int area) =>
            Get<int>("GetScriptAreaScenarioPointCount", area);

        // Resolve an animation item to its motion dictionary and clip hashes.
        public static bool GetAnimItemMotionClip(uint itemHash, out uint dictionaryHash, out uint clipHash)
        {
            dictionaryHash = clipHash = 0;
            List<object> r = Resource.Current.Call("GetAnimItemMotionClip", itemHash);
            if (r.Count != 3 || !(bool)Conv.To(r[0], typeof(bool))) return false;
            dictionaryHash = (uint)Conv.To(r[1], typeof(uint));
            clipHash = (uint)Conv.To(r[2], typeof(uint));
            return true;
        }

        // Counts scenario points using a temporary box; returns -1 if creation or validation fails.
        public static int GetScenarioPointCountInBox(float x, float y, float z, float scaleX, float scaleY, float scaleZ) =>
            Get<int>("GetScenarioPointCountInBox", x, y, z, scaleX, scaleY, scaleZ);
        public static bool GetAnimItemClipData(uint itemHash, out uint dictionaryHash, out uint clipHash,
            out float phase, out float value36, out float rate, out uint flags)
        {
            dictionaryHash = clipHash = flags = 0;
            phase = value36 = rate = 0;
            List<object> r = Resource.Current.Call("GetAnimItemClipData", itemHash);
            if (r.Count != 7 || !(bool)Conv.To(r[0], typeof(bool))) return false;
            dictionaryHash = (uint)Conv.To(r[1], typeof(uint));
            clipHash = (uint)Conv.To(r[2], typeof(uint));
            phase = (float)Conv.To(r[3], typeof(float));
            value36 = (float)Conv.To(r[4], typeof(float));
            rate = (float)Conv.To(r[5], typeof(float));
            flags = (uint)Conv.To(r[6], typeof(uint));
            return true;
        }
        /// <summary>Records animation item cooldown for four owner words in script order. Return 1 does not confirm an update.</summary>
        public static int MarkAnimItemUsed(int item, uint owner0, uint owner1, uint owner2, uint owner3) =>
            Get<int>("MarkAnimItemUsed", item, owner0, owner1, owner2, owner3);

        // Basic animation item selection with a finite vector context, no opaque inputs.
        public static uint SelectAnimItemBasic(uint setHash, float x, float y, float z) =>
            Get<uint>("SelectAnimItemBasic", setHash, x, y, z);
        // Boot interaction, literal door index 5, typed vehicle reference.
        // The native accepts a VM-array pointer; only the host constructs that array.
        public static uint[] GetAllVehicleTags(int vehicle) =>
            Get<uint[]>("GetAllVehicleTags", vehicle) ?? Array.Empty<uint>();
        public static uint[] N_0x6701043b76f92249(int vehicle) => GetAllVehicleTags(vehicle);
        // The host supplies fixed-size output storage; no caller pointer is accepted.
        public static int[] GetShopTypesForVehicleItem(int item) =>
            Get<int[]>("GetShopTypesForVehicleItem", item) ?? Array.Empty<int>();
        public static int[] GetShopTypesForModItem(int item) =>
            Get<int[]>("GetShopTypesForModItem", item) ?? Array.Empty<int>();
        public static int[] N_0xe9dbc6aee3ca9477(int item) => GetShopTypesForVehicleItem(item);
        public static int[] N_0xedf4bcce7422ed10(int item) => GetShopTypesForModItem(item);
        public static bool GetVehicleMakeTextInfoFromModel(ulong model, out ulong textKey, out uint label)
        {
            textKey = 0; label = 0;
            List<object> r = Resource.Current.Call("GetVehicleMakeTextInfoFromModel", unchecked((long)model));
            if (r.Count != 3 || !(bool)Conv.To(r[0], typeof(bool))) return false;
            textKey = unchecked((ulong)(long)Conv.To(r[1], typeof(long)));
            label = (uint)Conv.To(r[2], typeof(uint));
            return true;
        }
        public static bool N_0x71baf6da5f71a88f(ulong model, out ulong textKey, out uint label) =>
            GetVehicleMakeTextInfoFromModel(model, out textKey, out label);
        public static ulong N_0x23abd12a62a2b452(ulong model) =>
            unchecked((ulong)Get<long>("N_0x23abd12a62a2b452", unchecked((long)model)));
        public static ulong N_0x9226881282a84ea0(ulong model) =>
            unchecked((ulong)Get<long>("N_0x9226881282a84ea0", unchecked((long)model)));
        public static ulong N_0x925cced065f1d275(ulong model) =>
            unchecked((ulong)Get<long>("N_0x925cced065f1d275", unchecked((long)model)));
        public static void N_0xf5794c05d9290abc(int vehicle, out ulong key) =>
            key = unchecked((ulong)Get<long>("N_0xf5794c05d9290abc", vehicle));
        private static bool CheckVehicleModelTags(string name, ulong model, uint[] tags)
        {
            if (tags == null || tags.Length > 64) return false;
            var args = new object[tags.Length + 1];
            args[0] = unchecked((long)model);
            for (int i = 0; i < tags.Length; ++i) args[i + 1] = (long)tags[i];
            return Get<bool>(name, args);
        }
        public static bool DoesVehicleModelHaveAllTags(ulong model, params uint[] tags) =>
            CheckVehicleModelTags("DoesVehicleModelHaveAllTags", model, tags);
        public static bool DoesVehicleModelHaveAnyTag(ulong model, params uint[] tags) =>
            CheckVehicleModelTags("DoesVehicleModelHaveAnyTag", model, tags);
        public static bool DoesVehicleHaveAllTags(int vehicle, params uint[] tags) =>
            vehicle > 0 && tags != null && tags.Length > 0 && CheckVehicleModelTags("DoesVehicleHaveAllTags", (ulong)vehicle, tags);
        public static bool DoesVehicleHaveAnyTag(int vehicle, params uint[] tags) =>
            vehicle > 0 && tags != null && tags.Length > 0 && CheckVehicleModelTags("DoesVehicleHaveAnyTag", (ulong)vehicle, tags);
        public static bool FindVehiclePart(int vehicle, int partHash, out int matchedHash)
        {
            var r = Resource.Current.Call("FindVehiclePart", vehicle, partHash);
            bool found = r.Count == 2 && (bool)Conv.To(r[0], typeof(bool));
            matchedHash = found ? (int)Conv.To(r[1], typeof(int)) : 0;
            return found;
        }
        public static void PickVehicleModelFromPopulationSet(int set, out long modelKey, out int variation)
        {
            var r = Resource.Current.Call("PickVehicleModelFromPopulationSet", set);
            modelKey = -1;
            variation = -1;
            if (r.Count != 3) return;
            int lo = (int)Conv.To(r[0], typeof(int)), hi = (int)Conv.To(r[1], typeof(int));
            modelKey = unchecked((long)((ulong)(uint)lo | ((ulong)(uint)hi << 32)));
            variation = (int)Conv.To(r[2], typeof(int));
        }
        public static bool GetVehicleTowingVehicle(int vehicle, out int parent)
        {
            var r = Resource.Current.Call("GetVehicleTowingVehicle", vehicle);
            parent = r.Count == 2 && (bool)Conv.To(r[0], typeof(bool)) ? (int)Conv.To(r[1], typeof(int)) : 0;
            return parent != 0;
        }
        public static int GetRandomVehicleInXyArea(float minX, float minY, float maxX, float maxY) =>
            Get<int>("GetRandomVehicleInXyArea", minX, minY, maxX, maxY);
        public static bool TryGetVehiclePaintItemRgb(int item, out int red, out int green, out int blue)
        {
            var r = Resource.Current.Call("TryGetVehiclePaintItemRgb", item);
            red = r.Count == 4 ? (int)Conv.To(r[1], typeof(int)) : default(int);
            green = r.Count == 4 ? (int)Conv.To(r[2], typeof(int)) : default(int);
            blue = r.Count == 4 ? (int)Conv.To(r[3], typeof(int)) : default(int);
            return r.Count == 4 && (bool)Conv.To(r[0], typeof(bool));
        }
        public static bool IsRouteVehicleGoingWrongWay(int vehicle, out bool movingFast, out bool reversingAgainstRoute)
        {
            var r = Resource.Current.Call("IsRouteVehicleGoingWrongWay", vehicle);
            movingFast = r.Count == 3 ? (bool)Conv.To(r[1], typeof(bool)) : default(bool);
            reversingAgainstRoute = r.Count == 3 ? (bool)Conv.To(r[2], typeof(bool)) : default(bool);
            return r.Count == 3 && (bool)Conv.To(r[0], typeof(bool));
        }
        public static void SetVehicleControlInputFloat(int vehicle, int key, float value, int flags)
        {
            Run("SetVehicleControlInputFloat", vehicle, key, value, flags);
        }
        public static void SetVehicleControlInputInt(int vehicle, int key, int value, int flags)
        {
            Run("SetVehicleControlInputInt", vehicle, key, value, flags);
        }
        public static void SetVehicleControlInputEnabled(int vehicle, int key, bool enabled)
        {
            Run("SetVehicleControlInputEnabled", vehicle, key, enabled);
        }
        public static bool TryGetVehicleControlInputInt(int vehicle, int key, out int value)
        {
            var r = Resource.Current.Call("TryGetVehicleControlInputInt", vehicle, key);
            value = r.Count == 2 ? (int)Conv.To(r[1], typeof(int)) : default(int);
            return r.Count == 2 && (bool)Conv.To(r[0], typeof(bool));
        }
        public static bool TryGetVehicleControlInputFloat(int vehicle, int key, out float value)
        {
            var r = Resource.Current.Call("TryGetVehicleControlInputFloat", vehicle, key);
            value = r.Count == 2 ? (float)Conv.To(r[1], typeof(float)) : default(float);
            return r.Count == 2 && (bool)Conv.To(r[0], typeof(bool));
        }
        public static uint GetPedKnownLootTables(int ped, out uint secondary)
        {
            var r = Resource.Current.Call("GetPedKnownLootTables", ped);
            secondary = r.Count == 2 ? (uint)Conv.To(r[1], typeof(uint)) : 0u;
            return r.Count == 2 ? (uint)Conv.To(r[0], typeof(uint)) : 0u;
        }
        public static void SetPedDecisionTarget(int ped, int target) => Run("SetPedDecisionTarget", ped, target);
        public static void RequestPedHandPropVisibility(int ped, bool leftHand, bool option) => Run("RequestPedHandPropVisibility", ped, leftHand, option);
        public static void ResetPedHandPropVisibility(int ped, bool leftHand) => Run("ResetPedHandPropVisibility", ped, leftHand);
        public static void RequestPedTimedState(int ped, int key0, int key1, int durationMs) => Run("RequestPedTimedState", ped, key0, key1, durationMs);
        public static bool HasPedLeftHandAttachment(int ped) => Get<bool>("HasPedLeftHandAttachment", ped);
        public static bool HasPedRightHandAttachment(int ped) => Get<bool>("HasPedRightHandAttachment", ped);
        public static int GetPedItemInteractionQueryKind(int ped) => Get<int>("GetPedItemInteractionQueryKind", ped);
        public static bool ArePedMeleeActionDisableFlagsSet(int ped, int lowWord, int highWord) => Get<bool>("ArePedMeleeActionDisableFlagsSet", ped, lowWord, highWord);
        public static bool CanPedPickUpItemByKey(int ped, int lowWord, int highWord) => Get<bool>("CanPedPickUpItemByKey", ped, lowWord, highWord);
        public static void SetPedMeleeAttackTimer(int ped, float minMs, float maxMs, int actionHash) => Run("SetPedMeleeAttackTimer", ped, minMs, maxMs, actionHash);
        public static void SetPedTargetActionDisableFlags(int ped, int lowWord, int highWord) => Run("SetPedTargetActionDisableFlags", ped, lowWord, highWord);
        public static void ClearPedTargetActionDisableFlags(int ped, int lowWord, int highWord) => Run("ClearPedTargetActionDisableFlags", ped, lowWord, highWord);
        public static bool ArePedTargetActionDisableFlagsSet(int ped, int lowWord, int highWord) => Get<bool>("ArePedTargetActionDisableFlagsSet", ped, lowWord, highWord);
        public static int GetPedDamageSource(int ped, out uint weaponHash)
        {
            var r = Resource.Current.Call("GetPedDamageSource", ped);
            weaponHash = r.Count == 2 ? (uint)Conv.To(r[1], typeof(uint)) : 0u;
            return r.Count == 2 ? (int)Conv.To(r[0], typeof(int)) : 0;
        }
        public static bool GetPointForPedItemInteraction(int ped, bool option, out Vector3 point)
        {
            point = new Vector3(0, 0, 0);
            var r = Resource.Current.Call("GetPointForPedItemInteraction", ped, option);
            if (r.Count != 4 || !(bool)Conv.To(r[0], typeof(bool))) return false;
            point = new Vector3((float)Conv.To(r[1], typeof(float)), (float)Conv.To(r[2], typeof(float)), (float)Conv.To(r[3], typeof(float)));
            return true;
        }
        public static bool RequestPedRelaxRagdoll(int ped, int minimumMs, int maximumMs) =>
            Get<bool>("RequestPedRelaxRagdoll", ped, minimumMs, maximumMs);
        public static bool TaskVehicleBootInteraction(int ped, int vehicle, bool option) =>
            Get<bool>("TaskVehicleBootInteraction", ped, vehicle, option);

        // Rappel task with an existing engine rope reference; ignored legacy cells are zero.
        public static void TaskRappelDownWallWithRope(int ped, int rope) =>
            Run("TaskRappelDownWallWithRope", ped, rope);

        // Advanced investigation, coordinate branch only; optional references are absent.
        public static void TaskInvestigateAdvancedAtCoord(int ped, float x, float y, float z) =>
            Run("TaskInvestigateAdvancedAtCoord", ped, x, y, z);

        // Coordinate-only type 2 interaction with an explicit selector.
        public static bool TaskEntityInteractionAtCoord(int ped, uint selector, float x, float y, float z) =>
            selector != 0 && Get<bool>("TaskEntityInteractionAtCoord", ped, selector, x, y, z);

        // Restricted coordinate-target variant. Exact gameplay noun is unverified.
        public static bool TaskEntityInteractionMode2AtCoord(int ped, float x, float y, float z) =>
            Get<bool>("TaskEntityInteractionMode2AtCoord", ped, x, y, z);

        // Restricted drop: the target must be the ped's first carried entity.
        public static void TaskDropCarriedEntity(int ped, int carriedEntity) =>
            Run("TaskDropCarriedEntity", ped, carriedEntity);

        // VI:MP extension: 64-byte target output, copied by the host into safe script values.
        // The public meanings of the two words and vectors remain unverified.
        public static bool TryGetItemInteractionTargetData(int ped, out int targetEntity,
            out uint word16, out uint word20, out Vector3 vector32, out Vector3 vector48)
        {
            targetEntity = 0;
            word16 = word20 = 0;
            vector32 = vector48 = new Vector3(0, 0, 0);
            List<object> r = Resource.Current.Call("GetItemInteractionTargetData", ped, null);
            if (r.Count != 10 || !(bool)Conv.To(r[0], typeof(bool))) return false;
            targetEntity = (int)Conv.To(r[1], typeof(int));
            word16 = (uint)Conv.To(r[2], typeof(uint));
            word20 = (uint)Conv.To(r[3], typeof(uint));
            vector32 = new Vector3((float)Conv.To(r[4], typeof(float)), (float)Conv.To(r[5], typeof(float)), (float)Conv.To(r[6], typeof(float)));
            vector48 = new Vector3((float)Conv.To(r[7], typeof(float)), (float)Conv.To(r[8], typeof(float)), (float)Conv.To(r[9], typeof(float)));
            return true;
        }

        public static bool TryGetFishingTaskState(int ped, out int state)
        {
            List<object> r = Resource.Current.Call("GetFishingTaskState", ped, null);
            bool ok = r.Count == 2 && (bool)Conv.To(r[0], typeof(bool));
            state = ok ? (int)Conv.To(r[1], typeof(int)) : 0;
            return ok;
        }

        public static bool TryGetFishingReelInput(int ped, out float value)
        {
            List<object> r = Resource.Current.Call("GetFishingReelInput", ped, null);
            bool ok = r.Count == 2 && (bool)Conv.To(r[0], typeof(bool));
            value = ok ? (float)Conv.To(r[1], typeof(float)) : 0f;
            return ok;
        }

        public static int AssistedMovementGetRouteProgress(out int index)
        {
            List<object> r = Resource.Current.Call("AssistedMovementGetRouteProgress", new object[] { null });
            int progress = r.Count == 2 ? (int)Conv.To(r[0], typeof(int)) : -1;
            index = progress == -1 ? -1 : (int)Conv.To(r[1], typeof(int));
            return progress;
        }

        private static bool ReadTaskOutput<T>(List<object> r, out T value)
        {
            bool ok = r.Count == 2 && (bool)Conv.To(r[0], typeof(bool));
            value = ok ? (T)Conv.To(r[1], typeof(T)) : default(T);
            return ok;
        }

        public static bool TryGetWaypointRecordingCount(int recording, out int count) =>
            ReadTaskOutput(Resource.Current.Call("WaypointRecordingGetNumPoints", recording, null), out count);

        public static bool TryGetWaypointRecordingCoord(int recording, int index, out Vector3 coord) =>
            ReadTaskOutput(Resource.Current.Call("WaypointRecordingGetCoord", recording, index, null), out coord);

        public static bool TryGetClosestRecordedWaypoint(int recording, Vector3 position, int p3, int p4, out int index) =>
            ReadTaskOutput(Resource.Current.Call("WaypointRecordingGetClosestWaypoint", recording, position, null, p3, p4), out index);

        public static int OpenTaskSequence()
        {
            List<object> r = Resource.Current.Call("OpenSequenceTask", new object[] { null });
            return r.Count == 1 ? (int)Conv.To(r[0], typeof(int)) : -1;
        }

        public static void ClearTaskSequence(ref int sequence)
        {
            List<object> r = Resource.Current.Call("ClearSequenceTask", sequence);
            if (r.Count == 1) sequence = (int)Conv.To(r[0], typeof(int));
        }

        public static void DeleteEntity(ref int entity)
        {
            Run("DeleteEntity", entity);
            entity = 0;
        }

        public static void DeleteObject(ref int obj)
        {
            Run("DeleteObject", obj);
            obj = 0;
        }

        public static void DeletePed(ref int ped)
        {
            Run("DeletePed", ped);
            ped = 0;
        }

        public static void DeleteVehicle(ref int vehicle)
        {
            Run("DeleteVehicle", vehicle);
            vehicle = 0;
        }

        public static void DisableControlAction(int padIndex, int control, bool disable) => Run("DisableControlAction", padIndex, control, disable);
        // Compatibility with existing compiled CitizenFX resources: keep this 32-bit signature.
        public static uint GetEntityModel(int entity) => Get<uint>("GetEntityModel", entity);
        public static ulong GetEntityModelKey(int entity) => Get<ulong>("GetEntityModel", entity);
        public static int GetGameTimer() => Get<int>("GetGameTimer");
        /// <summary>VI:MP extension: the server's clock in ms, the same moment on the server and every client. Here, the
        /// game's estimate from the pings; null until the server first answers.</summary>
        public static long? GetVimpServerTime()
        {
            List<object> r = Resource.Current.Call("GetVimpServerTime");
            return r.Count > 0 && r[0] != null ? Convert.ToInt64(r[0]) : null;
        }
        public static void ProfilerEnterScope(string scopeName) => Run("ProfilerEnterScope", scopeName);
        public static void ProfilerExitScope() => Run("ProfilerExitScope");
        public static bool ProfilerIsRecording() => Get<bool>("ProfilerIsRecording");
        public static uint GetHashKey(string hash) => Get<uint>("GetHashKey", hash);
        public static int GetPlayerPed(int playerId) => Get<int>("GetPlayerPed", playerId);
        public static bool IsPlayerDead(int player) => Get<bool>("IsPlayerDead", player);
        public static bool NetworkIsPlayerActive(int playerId) => Get<bool>("NetworkIsPlayerActive", playerId);
        public static void SetPlayerModel(int player, InputArgument model) => Run("SetPlayerModel", player, model);

        public static int PlayerId() => Get<int>("PlayerId");
        public static int GetPlayerServerId(int player) => Get<int>("GetPlayerServerId", player);
        public static int GetPlayerFromServerId(int serverId) => Get<int>("GetPlayerFromServerId", serverId);
        public static string GetPlayerName(int player) => Get<string>("GetPlayerName", player);
        public static object GetActivePlayers() => Get<object>("GetActivePlayers");
        public static bool NetworkIsPlayerConnected(int player) => Get<bool>("NetworkIsPlayerConnected", player);
        public static bool NetworkIsPlayerTalking(int player) => Get<bool>("NetworkIsPlayerTalking", player);
        public static bool NetworkIsSessionStarted() => Get<bool>("NetworkIsSessionStarted");
        public static int GetPlayerFromStateBagName(string bagName) => Get<int>("GetPlayerFromStateBagName", bagName);
        public static int GetEntityFromStateBagName(string bagName) => Get<int>("GetEntityFromStateBagName", bagName);
        public static int GetEntityHandleFromStateBagName(string bagName) => Get<int>("GetEntityHandleFromStateBagName", bagName);
        public static string GetEntityStateBagNameFromHandle(int entity) => Get<string>("GetEntityStateBagNameFromHandle", entity);
        public static int GetVehiclePedIsIn(int ped, bool lastVehicle) => Get<int>("GetVehiclePedIsIn", ped, lastVehicle);
        public static float? GetVehicleFuelLevel(int vehicle) => Get<float?>("GetVehicleFuelLevel", vehicle);
        public static bool TryGetVehicleFuelState(int vehicle, out float capacity, out float level, out float fraction)
        {
            capacity = level = fraction = 0f;
            var state = Get<IDictionary<string, float>>("GetVehicleFuelState", vehicle);
            return state != null && state.TryGetValue("capacity", out capacity) && state.TryGetValue("level", out level)
                && state.TryGetValue("fraction", out fraction);
        }
        public static bool SetVehicleFuelLevel(int vehicle, float litres) => Get<bool>("SetVehicleFuelLevel", vehicle, litres);
        public static bool SetVehicleFuelFraction(int vehicle, float fraction) => Get<bool>("SetVehicleFuelFraction", vehicle, fraction);
        public static int CreateVehicle(InputArgument modelHash, float x, float y, float z, float heading, bool isNetwork, bool netMissionEntity) =>
            throw new InvalidOperationException("the game makes a vehicle over a few frames here: use await World.CreateVehicle(model, position, heading)");
        public static void GiveWeaponToPed(int ped, InputArgument weaponHash, int ammoCount, bool isHidden, bool bForceInHand) =>
            Run("GiveWeaponToPed", ped, weaponHash, ammoCount, isHidden, bForceInHand);
        public static object GetPlayerOutfit() => Get<object>("GetPlayerOutfit");
        public static void SetPlayerOutfit(object outfit) => Run("SetPlayerOutfit", outfit);
        public static bool SetPedBodyShape(int ped, object controls) => Get<bool>("SetPedBodyShape", ped, controls);
        public static object GetPedBodyShape(int ped) => Get<object>("GetPedBodyShape", ped);
        public static object GetPedBodyControls(int ped) => Get<object>("GetPedBodyControls", ped);
        public static bool SetPedBodyScale(int ped, float scale) => Get<bool>("SetPedBodyScale", ped, scale);
        public static bool ResetPedBody(int ped) => Get<bool>("ResetPedBody", ped);
        public static int GetPlayerModelChangeState() => Get<int>("GetPlayerModelChangeState");
        public static bool GetGroundZFor_3dCoord(float x, float y, float z, ref float groundZ, bool ignoreWater)
        {
            List<object> r = Resource.Current.Call("GetGroundZFor_3dCoord", x, y, z);
            if (r.Count > 1) groundZ = (float)Conv.To(r[1], typeof(float));
            return r.Count > 0 && (bool)Conv.To(r[0], typeof(bool));
        }

        public static int GetGameBuildNumber() => unchecked((int)Get<uint>("GetGameBuildNumber"));
        public static string GetCurrentServerEndpoint() => Get<string>("GetCurrentServerEndpoint");
        public static string GetGameName() => Get<string>("GetGameName");
        public static bool IsDuplicityVersion() => false;
        public static bool IsPauseMenuActive() => Get<bool>("IsPauseMenuActive");

        /// <summary>Requests a game frame and returns its request ID. The callback receives (JPEG data URI, null)
        /// or (null, error) on the script thread. Stopping the resource discards outstanding requests.</summary>
        /// <param name="callback">Receives the data URI and error, in that order.</param>
        /// <param name="width">Maximum width in pixels. The image keeps its aspect ratio.</param>
        /// <param name="quality">JPEG quality greater than 0 and at most 1. Other values use 0.92.</param>
        /// <returns>A positive request ID, or zero when the queue is full.</returns>
        public static uint TakeVimpScreenshot(Action<string, string> callback, int width = 1280, double quality = 0.92)
        {
            ArgumentNullException.ThrowIfNull(callback);
            var options = new Dictionary<string, object> { ["width"] = width, ["quality"] = quality };
            var done = new RawFunction((_, args) =>
            {
                callback(args[0] as string, args[1] as string);
                return Resource.NoValue;
            }, once: true);
            return Get<uint>("TakeVimpScreenshot", options, done.AsDelegate());
        }

        public static int GetRenderingCam() => Get<int>("GetRenderingCam");
        public static void SetControlNormal(int padIndex, int control, float amount) => Run("SetControlNormal", padIndex, control, amount);
        public static void ExecuteCommand(string commandString) => Run("ExecuteCommand", commandString);
        public static void RegisterCommand(string commandName, InputArgument handler, bool restricted) => Run("RegisterCommand", commandName, handler, restricted);
        public static void RegisterKeyMapping(string commandString, string description, string defaultMapper, string defaultParameter) =>
            Run("RegisterKeyMapping", commandString, description, defaultMapper, defaultParameter);

        public static void TriggerEventInternal(string eventName, string eventPayload, int payloadLength) => Run("TriggerEventInternal", eventName, eventPayload, payloadLength);
        public static void TriggerServerEventInternal(string eventName, string eventPayload, int payloadLength) => Run("TriggerServerEventInternal", eventName, eventPayload, payloadLength);
        public static void TriggerLatentServerEventInternal(string eventName, string eventPayload, int payloadLength, int bps) =>
            Run("TriggerLatentServerEventInternal", eventName, eventPayload, payloadLength, bps);
        public static string GetInvokingResource() => Get<string>("GetInvokingResource");
        public static void CancelEvent() => Run("CancelEvent");
        public static bool WasEventCanceled() => Get<bool>("WasEventCanceled");

        public static string GetConvar(string varName, string default_) => Get<string>("GetConvar", varName, default_);
        public static int GetConvarInt(string varName, int default_) => Get<int>("GetConvarInt", varName, default_);
        public static float GetConvarFloat(string varName, float default_) => Get<float>("GetConvarFloat", varName, default_);
        public static bool GetConvarBool(string varName, bool default_) => Get<bool>("GetConvarBool", varName, default_);
        public static int AddConvarChangeListener(string conVarFilter, InputArgument handler) => Get<int>("AddConvarChangeListener", conVarFilter, handler);
        public static void RemoveConvarChangeListener(int cookie) => Run("RemoveConvarChangeListener", cookie);

        public static string GetCurrentResourceName() => Resource.Current.Name;
        public static int GetNumResources() => Get<int>("GetNumResources");
        public static string GetResourceByFindIndex(int findIndex) => Get<string>("GetResourceByFindIndex", findIndex);
        public static string GetResourceState(string resourceName) => Get<string>("GetResourceState", resourceName);
        public static string LoadResourceFile(string resourceName, string fileName) => Get<string>("LoadResourceFile", resourceName, fileName);
        public static string GetResourcePath(string resourceName) => Get<string>("GetResourcePath", resourceName);
        public static int GetInstanceId() => Get<int>("GetInstanceId");

        public static void SetResourceKvp(string key, string value) => Run("SetResourceKvp", key, value);
        public static void SetResourceKvpInt(string key, int value) => Run("SetResourceKvpInt", key, value);
        public static void SetResourceKvpFloat(string key, float value) => Run("SetResourceKvpFloat", key, value);
        public static void SetResourceKvpNoSync(string key, string value) => Run("SetResourceKvpNoSync", key, value);
        public static string GetResourceKvpString(string key) => Get<string>("GetResourceKvpString", key);
        public static int GetResourceKvpInt(string key) => Get<int>("GetResourceKvpInt", key);
        public static float GetResourceKvpFloat(string key) => Get<float>("GetResourceKvpFloat", key);
        public static void DeleteResourceKvp(string key) => Run("DeleteResourceKvp", key);

        public static object GetStateBagValue(string bagName, string key) => Get<object>("GetStateBagValue", bagName, key);
        public static void SetStateBagValue(string bagName, string keyName, string valueData, int valueLength, bool replicated) =>
            Run("SetStateBagValue", bagName, keyName, valueData, valueLength, replicated);
        public static bool StateBagHasKey(string bagName, string key) => Get<bool>("StateBagHasKey", bagName, key);
        public static int AddStateBagChangeHandler(string keyFilter, string bagFilter, InputArgument handler) =>
            Get<int>("AddStateBagChangeHandler", keyFilter, bagFilter, handler);
        public static void RemoveStateBagChangeHandler(int cookie) => Run("RemoveStateBagChangeHandler", cookie);

        public static int NetworkGetNetworkIdFromEntity(int entity) => Get<int>("NetworkGetNetworkIdFromEntity", entity);
        public static int NetworkGetEntityFromNetworkId(int netId) => Get<int>("NetworkGetEntityFromNetworkId", netId);
        public static bool NetworkDoesNetworkIdExist(int netId) => Get<bool>("NetworkDoesNetworkIdExist", netId);
        public static bool NetworkDoesEntityExistWithNetworkId(int netId) => Get<bool>("NetworkDoesEntityExistWithNetworkId", netId);
        public static bool NetworkGetEntityIsNetworked(int entity) => Get<bool>("NetworkGetEntityIsNetworked", entity);
        public static int NetworkGetEntityOwner(int entity) => Get<int>("NetworkGetEntityOwner", entity);
        public static bool NetworkHasControlOfEntity(int entity) => Get<bool>("NetworkHasControlOfEntity", entity);
        public static bool NetworkHasControlOfNetworkId(int netId) => Get<bool>("NetworkHasControlOfNetworkId", netId);
        public static bool NetworkRequestControlOfEntity(int entity) => Get<bool>("NetworkRequestControlOfEntity", entity);
        public static bool NetworkRequestControlOfNetworkId(int netId) => Get<bool>("NetworkRequestControlOfNetworkId", netId);
        public static int VehToNet(int vehicle) => Get<int>("VehToNet", vehicle);
        public static int PedToNet(int ped) => Get<int>("PedToNet", ped);
        public static int ObjToNet(int obj) => Get<int>("ObjToNet", obj);
        public static int NetToVeh(int netId) => Get<int>("NetToVeh", netId);
        public static int NetToPed(int netId) => Get<int>("NetToPed", netId);
        public static int NetToObj(int netId) => Get<int>("NetToObj", netId);
        public static int NetToEnt(int netId) => Get<int>("NetToEnt", netId);
        public static object GetGamePool(string poolName) => Get<object>("GetGamePool", poolName);
        public static int FindFirstPed(ref int outEntity) => FindFirst("FindFirstPed", ref outEntity);
        public static bool FindNextPed(int findHandle, ref int outEntity) => FindNext("FindNextPed", findHandle, ref outEntity);
        public static void EndFindPed(int findHandle) => Run("EndFindPed", findHandle);
        public static int FindFirstVehicle(ref int outEntity) => FindFirst("FindFirstVehicle", ref outEntity);
        public static bool FindNextVehicle(int findHandle, ref int outEntity) => FindNext("FindNextVehicle", findHandle, ref outEntity);
        public static void EndFindVehicle(int findHandle) => Run("EndFindVehicle", findHandle);
        public static int FindFirstObject(ref int outEntity) => FindFirst("FindFirstObject", ref outEntity);
        public static bool FindNextObject(int findHandle, ref int outEntity) => FindNext("FindNextObject", findHandle, ref outEntity);
        public static void EndFindObject(int findHandle) => Run("EndFindObject", findHandle);
        public static int FindFirstPickup(ref int outEntity) => FindFirst("FindFirstPickup", ref outEntity);
        public static bool FindNextPickup(int findHandle, ref int outEntity) => FindNext("FindNextPickup", findHandle, ref outEntity);
        public static void EndFindPickup(int findHandle) => Run("EndFindPickup", findHandle);

        private static int FindFirst(string name, ref int outEntity)
        {
            List<object> r = Resource.Current.Call(name);
            outEntity = r.Count > 1 ? (int)Conv.To(r[1], typeof(int)) : 0;
            return r.Count > 0 ? (int)Conv.To(r[0], typeof(int)) : 0;
        }

        private static bool FindNext(string name, int findHandle, ref int outEntity)
        {
            List<object> r = Resource.Current.Call(name, findHandle);
            outEntity = r.Count > 1 ? (int)Conv.To(r[1], typeof(int)) : 0;
            return r.Count > 0 && (bool)Conv.To(r[0], typeof(bool));
        }

        public static void SendNuiMessage(string jsonString) => Run("SendNuiMessage", jsonString);
        public static void SetNuiFocus(bool hasFocus, bool hasCursor) => Run("SetNuiFocus", hasFocus, hasCursor);
        public static void SetNuiFocusKeepInput(bool keepInput) => Run("SetNuiFocusKeepInput", keepInput);
        public static bool IsNuiFocused() => Get<bool>("IsNuiFocused");
        public static bool IsNuiFocusKeepingInput() => Get<bool>("IsNuiFocusKeepingInput");
        public static void RegisterNuiCallbackType(string callbackType) => Run("RegisterNuiCallbackType", callbackType);
        public static void RegisterNuiCallback(string callbackType, InputArgument callback) => Run("RegisterNuiCallback", callbackType, callback);
        public static void SetCursorLocation(float x, float y) => Run("SetCursorLocation", x, y);

        // DUI: a page on the screen of an object (docs/NUI.md).
        public static int CreateDui(string url, int width, int height) => Get<int>("CreateDui", url, width, height);
        public static void DestroyDui(int dui) => Run("DestroyDui", dui);
        public static bool IsDuiAvailable(int dui) => Get<bool>("IsDuiAvailable", dui);
        public static string GetDuiHandle(int dui) => Get<string>("GetDuiHandle", dui);
        public static void SetDuiUrl(int dui, string url) => Run("SetDuiUrl", dui, url);
        public static void SendDuiMessage(int dui, string jsonString) => Run("SendDuiMessage", dui, jsonString);
        public static void SendDuiMouseMove(int dui, int x, int y) => Run("SendDuiMouseMove", dui, x, y);
        public static void SendDuiMouseDown(int dui, string button) => Run("SendDuiMouseDown", dui, button);
        public static void SendDuiMouseUp(int dui, string button) => Run("SendDuiMouseUp", dui, button);
        public static void SendDuiMouseWheel(int dui, int deltaY, int deltaX) => Run("SendDuiMouseWheel", dui, deltaY, deltaX);
        public static bool SetVimpDuiOnEntity(int dui, int entity, int target = 0, int perSecond = 30) => Get<bool>("SetVimpDuiOnEntity", dui, entity, target, perSecond);
        public static bool SetVimpDuiTexture(int dui, int texWidth, int texHeight, int perSecond = 30) => Get<bool>("SetVimpDuiTexture", dui, texWidth, texHeight, perSecond);
        public static void ClearVimpDuiTexture(int dui) => Run("SetVimpDuiTexture", dui);

        public static bool MumbleIsConnected() => Get<bool>("MumbleIsConnected");
        public static bool MumbleIsActive() => Get<bool>("MumbleIsActive");
        public static void MumbleSetActive(bool state) => Run("MumbleSetActive", state);
        public static bool MumbleIsPlayerTalking(int player) => Get<bool>("MumbleIsPlayerTalking", player);
        public static void MumbleSetVoiceChannel(int channel) => Run("MumbleSetVoiceChannel", channel);
        public static void MumbleClearVoiceChannel() => Run("MumbleClearVoiceChannel");
        public static void MumbleSetVoiceTarget(int targetId) => Run("MumbleSetVoiceTarget", targetId);
        public static void MumbleClearVoiceTarget(int targetId) => Run("MumbleClearVoiceTarget", targetId);
        public static void MumbleAddVoiceTargetChannel(int targetId, int channel) => Run("MumbleAddVoiceTargetChannel", targetId, channel);
        public static void MumbleAddVoiceTargetPlayerByServerId(int targetId, int serverId) => Run("MumbleAddVoiceTargetPlayerByServerId", targetId, serverId);
        public static void MumbleRemoveVoiceTargetPlayer(int targetId, int player) => Run("MumbleRemoveVoiceTargetPlayer", targetId, player);
        public static void MumbleSetTalkerProximity(float value) => Run("MumbleSetTalkerProximity", value);
        public static float MumbleGetTalkerProximity() => Get<float>("MumbleGetTalkerProximity");
        public static void MumbleSetVolumeOverrideByServerId(int serverId, float volume) => Run("MumbleSetVolumeOverrideByServerId", serverId, volume);
    }
}
