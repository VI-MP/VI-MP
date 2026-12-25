#!/usr/bin/env python3
"""Generate editor-only LuaLS declarations from VI:MP's scripting metadata."""
import argparse
import json
import pathlib
import re
import sys

# Keep generator execution from leaving untracked bytecode in the working tree.
sys.dont_write_bytecode = True
from gen_docs_catalog import check_cfx_coverage, load_prelude_globals

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUTPUT = ROOT / "sdk/luals"
SIDE = ("shared", "client", "server")
KEYWORDS = set("and break do else elseif end false for function goto if in local nil not or repeat return then true until while".split())
IDENT = re.compile(r"[A-Za-z_][A-Za-z_0-9]*\Z")
NATIVE = re.compile(r'^\{"([^"]+)",\s*0x([A-Fa-f\d]+)ull,\s*\'(.)\',\s*"([a-z]*)"\},', re.M)
TYPE = {
    "any": "any", "boolean": "boolean", "bool": "boolean", "entity": "VimpEntityHandle",
    "float": "number", "function": "function", "integer": "integer", "lightuserdata": "lightuserdata",
    "nil": "nil", "number": "number", "promise": "VimpPromise", "string": "string", "table": "table",
    "userdata": "userdata", "vector3": "VimpVector3", "VimpCallbackOptions": "VimpCallbackOptions",
}
# This small seed is checked against both published confidence and the client's actual Lua ABI.
# Slot args without an annotation in first-party metadata get neutral names, never guessed meanings.
NATIVE_SEED = (
    "HasEntityItemFlags", "CanAddOwnedEntity",
    "GetPlayerIdealAimTargetBone",
    "GetPlayerCurrentFocusEntity",
    "HasPlayerDataEntryById",
    "HasPlayerDataEntryByPair",
    "HasPlayerDataTrackEntry",
    "IsPlayerDataTableAvailable",
    "GetPlayerCurrentFocusInfo",
    "GetCurrentPlayerScriptAreaOfType",
    "DoesPedPassFishingPositionCheck",
    "DoesGravityWellExist",
    "IsPedComponent32Byte18Bit6Set",
    "DoesVehicleModelHaveAllTags", "DoesVehicleModelHaveAnyTag",
    "IsRequestHandleValid",
    "GetVehicleSpatialFallbackValue",
    "ResetPedBuddyAreas",
    "ApplyPedComponent47Override4", "ClearPedComponent47Override4",
    "AddPedBuddyReference", "DropPedBuddyReference",
    "ClearPedBuddyReferences",
    "ClearPedInventoryOverride50",
    "GetAllVehicleTags",
    "GetVehicleBounds",
    "AreVehiclePhysicsEntriesClear",
    "IsVehicleGatedFlag224Bit2Set",
    "IsTrainComponentD8Bit2Set",
    "IsVehicleParkingFlag7Set",
    "IsVehicleAttachmentByteA0Nonzero",
    "ApplyAllPedMeleeActionDisableFlags", "ClearAllPedMeleeActionDisableFlags",
    "ClearBoatMotionScalar",
    "ApplyBoatGroundingScalar",
    "ApplyTowArmFlag123", "ApplyTowArmFlag125", "ApplyTrainFlag9",
    "IsPedInteractionFlag244Set", "IsPedInteractionFlag245Set",
    "GetShopTypesForVehicleItem", "GetShopTypesForModItem",
    "ChangePedComponent43Flag3",
    "DoesVehicleHaveAllTags", "DoesVehicleHaveAnyTag",
    "IsFishingRodFlag29Bit3Set",
    "GetFishingRodLinkedEntity",
    "SetPedAiScalar184", "SetPedComponent43Mode1C8",
    "DoesEntityExist", "GetClockHours", "GetEntityCoords", "GetEntityHeading", "GetEntitySpeed",
    "ApplyLocalPlayerSpecialAbilityParams",
    "ClearRelationshipValueUpperBound",
    "ClearRelationshipValueLowerBound",
    "GetRelationshipValue",
    "GetRelationshipTier",
    "IsProtagonistRelationshipLevelLow",
    "IsProtagonistRelationshipLevelMedium",
    "IsProtagonistRelationshipLevelSuppressed",
    "IsSwitchPartnerActive",
    "GetLocalPlayerSaveAnchorPosition",
    "IsProtagonistPedReadyForSwitch",
    "GetScriptedInteractionCooldownState",
    "IsProtagonistRelationshipGoodOrBetter",
    "IsProtagonistRelationshipValueMaxed",
    "GetRelationshipState",
    "IsProtagonistRelationshipBelowGood",
    "IsProtagonistRelationshipHigh",
    "IsProtagonistRelationshipLevelLocked",
    "IsProtagonistRelationshipLevelMax",
    "IsProtagonistRelationshipLevelMin",
    "GetSuspicionLevelOfPed",
    "SetIsSwitchPartnerActive",
    "GetPartnerPlayerCharacterHash",
    "IsPlayerSpawned",
    "GetModifierForAiWeaponDamage",
    "GetLocalPlayerPedStateCode",
    "IsWantedLevelDisabled",
    "AreAnyPedsSuspiciousOfPlayer",
    "IsEntityBlockedForPlayerTargeting",
    "IsVehicleBlockedForPlayerInteraction",
    "DoesLocalPlayerInteractiveFocusExist",
    "IsEntityInPlayerVehicleTargetingBlockList",
    "IsIncludedInPedInteractiveFocus",
    "GetDiscoverableLinkedNameHash",
    "IsDiscoveredCharacterNameKnown",
    "GetPlayerLevelThresholdValue",
    "SetIdentityDiscoveryFeedEnabled",
    "SetIdentityDiscoveryBlocked",
    "IsPlayerCharacterSwapActive",
    "IsLocalPlayerVehicleControlTaskStateTwo",
    "GetDiscoverableNameHashForModel",
    "IsLocalPlayerPropertyDd068f98InRange1To10",
    "GetStandardNameHashForPedModel",
    "ResetPlayerVehicleTypeMask",
    "ResetPlayerProximityDistanceOverride",
    "ClearPlayerActionCategoryMask",
    "ResetPlayerBehaviourOverrideFlags",
    "AddPlayerActionCategoryBlocks",
    "SetPlayerBehaviourOverrideFlags",
    "BlockPlayerActivityFlags",
    "UnlockPlayerActivityFlags",
    "ClearLocalPlayerPositionOffsetFromVehicle",
    "ResetScriptedPlayerMoveSpeedMultiplier",
    "SetScriptedPlayerMoveSpeedMultiplier",
    "SetModifierForAiWeaponDamage",
    "BuildDiscoverableCharacterNameHashFromKey",
    "ConfigureLocalPlayerInfiniteBreath",
    "IsPropStorageBusy",
    "GetRoadNodeSpeedLimit",
    "HasAreaNavmeshBlockingFlag",
    "SetRelationshipState",
    "HasLocalPlayerEventMask2WithinGameDay",
    "HasLocalPlayerEventMask1WithinGameDay",
    "AdjustLocalPlayerInteractiveFocusAtCoordsWithHeading",
    "AdjustLocalPlayerInteractiveFocusAtCoords",
    "ApplyLocalSpecialFocusSelector",
    "ApplyLocalPlayerStateHashOverride",
    "ClearLocalPlayerStateHashOverride",
    "ResetLocalSpecialAbilitySlotZeroPartOne",
    "IsLocalSpecialAbilitySlotZeroActive",
    "IsLocalSpecialAbilitySlotZeroEnabled",
    "IsPlayerThresholdOverrideRequested",
    "IsLocalPlayerTeleportInactive",
    "MarkLocalPlayerStatePlaying",
    "MarkLocalPlayerStateDead",
    "MarkLocalPlayerStateArrested",
    "SetTimeOfLastArrestOrDeath",
    "IsPlayerGlobalRequirementIndexSet",
    "DoesEntitySupportObjectJoints",
    "GetDefaultDoorAutomaticDistance",
    "IsPropADoor",
    "IsDoorFlagSet",
    "HasDoorBarredFlag",
    "IsDoorOpen",
    "HasDoorUnlockOverrideFlag",
    "GetDoorTargetOpenRatio",
    "HasDoorInUseFlag",
    "HasDoorStuckFlag",
    "HasDoorPhysicsFlag",
    "IsBrokenDoor",
    "HasDoorBreachableFlag",
    "HasObjectDamageFlag",
    "HasPropStorage",
    "GetOffsetFromCoordAndRotationInWorldCoords",
    "GetObjectItemTypeHash",
    "GetEntityItemUseLimit",
    "GetEntityItemUseRatio",
    "HasEntityItemUseCount",
    "GetEntityItemUseCount",
    "IsObjectItemFlagSetOrTimeReached",
    "GetTotalPathLengthOfObject",
    "DoesObjectExist",
    "HasObjectItemUseCount",
    "ConfigurePrivatePropFragmentBit31",
    "ConfigurePrivatePropDamageBit0",
    "HasEntityObjectJoint",
    "IsGroupJointBroken",
    "GetDriveArticulatedJointSpeedStrength",
    "GetObjectJointDriveMagnitude",
    "IsGroupJointLatched",
    "DoesEntityHaveObjectJoints",
    "IsCoordInAngledArea",
    "CheckObjectOfTypeAtCoords",
    "GetObjectEffectParamWord",
    "GetObjectEffectParamFloat",
    "TryGetObjectGuidWords",
    "SetLocalObjectFragmentDamageScale",
    "SetLocalObjectBreakScale",
    "GetFishingTackleEntity",
    "IsFishingRodStateBit3Set",
    "GetObjectModelExtensionHash",
    "ApplyLocalObjectEffectBool",
    "ApplyLocalObjectEffectFloat",
    "ApplyLocalObjectEffectInt",
    "GetObjectPathSamplePosition",
    "ApplyPrivateFishingRodScalar94",
    "ApplyPrivateFishingRodLineTension",
    "ApplyPrivateFishingRodStateFlags",
    "ApplyPrivateFishingRodBit13",
    "ApplyPrivateFishingRodScalar9c",
    "DisableLocalObjectJointDrive",
    "HasEntityActivePropClaim",
    "IsEntityInHeldState",
    "IsEntityAnimalTypeIndexZero",
    "HasEntityCarryStateMask",
    "HasEntityCarryFlag",
    "IsEntityInParentCarryList",
    "HasEntityBeenDamagedByAnyEntity",
    "GetInventoryHashFromEntity",
    "GetEntityAppearanceStateHash",
    "GetEntityLinkedInteractionHash",
    "GetEntityFactionHash",
    "GetEntityDamageState",
    "GetEntityLootCashAmount",
    "HasEntityBeenDamagedByAnyOfType",
    "HasEntityTag",
    "IsEntityCarryBlockFlagSet",
    "IsEntityItemInteractionMaskBitSet",
    "IsEntityInteractionSlotEnabled",
    "GetHasEntityDamagedEntity",
    "IsEntityModelSlotBelowCount",
    "GetEntityLocalBoundingBox",
    "ConfigureLocalPropTowFlag",
    "ClearLocalPropLockonPosition",
    "GetEntityBoneIndexByTag",
    "GetEntityRenderTargetHash",
    "GetEntityInteractionTarget",
    "GetLastDrawnPositionOfEntityBone",
    "GetEntityDamageFromEntity",
    "GetEntityMostRecentDamager",
    "WasEntityOwnedByEntity",
    "HasEntityBeenDamagedByEntityRecently",
    "HasEntityBeenDamagedByEntityWithDamageType",
    "IsEntityLastDamagedByEntity",
    "IsEntityLinkedToArticulatedModel",
    "IsEntityInActiveScriptedScene",
    "DoesEntityScreenExtentMeetThreshold",
    "ClearLocalPropInteractionType",
    "ClearLocalPropInteractionMode",
    "ClearLocalPropInteractionAnimHash",
    "ClearLocalPropInteractionDistance",
    "IsEntityInBoundsOfScriptArea",
    "IsEntityInsideScriptArea",
    "IsEntityRenderTargetOfTypeReady",
    "IsEntityInWaterPhysically",
    "GetLastEntityDamageBySource",
    "GetFirstMatchingEntityDamageByType",
    "SetLocalPropAttachmentFlag",
    "GetNormalizedScreenSizeOfEntity",
    "GetEntityItemStateByte",
    "ClearLocalPropLootInteractionKey",
    "GetOwnedEntity",
    "GetEntityAttachedAtSlot",
    "GetEntityAttachedToPedRightHand",
    "GetEntityAttachedToPedLeftHand",
    "GetLastDrawnRotationOfEntityBone",
    "GetInteractionPointCoords",
    "GetInteractionPointTransform",
    "CountEntitiesWithTag",
    "GetCarriableObjectCarryType",
    "IsRoadSpawnSearchComplete",
    "DoesRoadNodeHaveFlag",
    "IsPointNearRoad",
    "GetSimulatedRouteCoordAndDirection",
    "GetJunctionEntranceClosestToCoords",
    "GetJunctionLightPhaseCountAtCoords",
    "IsRoadNodeRegionLoadedOrUnassigned",
    "GetJunctionIdClosestToCoords",
    "GetCurrentLocalPathNodeType",
    "GetVehicleNodePosition",
    "GetVehicleNodeType",
    "GetRandomRoadNodeWithBit3",
    "FindClosestPointOnRoad",
    "GetStreetNameAtCoord",
    "IsPedMotionFlagSet2Bit1",
    "AddPedBuddyAreaDefault",
    "AttachBlipToLocalPlayerRecord",
    "HasModelLoaded", "IsModelValid", "PlayerPedId", "RequestModel", "SetEntityHeading", "SetModelAsNoLongerNeeded",
)
NATIVE_SLOT = {"b": "boolean", "e": "VimpEntityHandle", "f": "number", "h": "VimpModelKey|string", "i": "integer", "v": "VimpVector3"}
AUDIO_AND_CODEC_ALIASES = {"CreateAudioSubmix", "FormatStackTrace", "json.encode", "msgpack.pack", "vector3"}

COMMON = """
--- Full-width GTA VI model key; Lua integers preserve all 64 bits as a signed bit pattern.
--- Model names/32-bit JOAAT hashes are not model keys.
---@alias VimpModelKey integer

--- Integer resource handle, not an engine pointer.
---@alias VimpEntityHandle integer

---@class VimpVector3
---@field x number
---@field y number
---@field z number
---@operator add(VimpVector3): VimpVector3
---@operator sub(VimpVector3): VimpVector3
---@operator len: number

---@class VimpPromise
---@field resolve fun(self: VimpPromise, value?: any)
---@field reject fun(self: VimpPromise, reason?: any)
---@field next fun(self: VimpPromise, callback: function)

---@class (exact) VimpCallbackOptions
---@field name string #Callback name in this resource, 1 to 128 bytes.
---@field timeout? integer #1 to 2147483647 ms. Defaults to vimp_callback_timeout_ms or 5000.
---@field cooldown? integer #0 to 2147483647 ms per resource, callback name and peer. Omit or set to 0 to bypass the cooldown.

---@class VimpStateBag
---@field [string] any
---@field set fun(self: VimpStateBag, key: string, value: any, replicate: boolean)

---@class VimpStateOwner
---@field state VimpStateBag

--- Defines exports by calling the table and calls other resources' exports by key.
---@class VimpExports
---@overload fun(name: string, fn: function)
---@field [string] table<string, function>
""".strip()


def read_json(rel: str):
    return json.loads((ROOT / rel).read_text(encoding="utf-8"))


def clean(text: str) -> str:
    return " ".join(text.split())


def identifier(name: str) -> bool:
    return bool(IDENT.fullmatch(name)) and name not in KEYWORDS


def name_parts(name: str) -> list[str]:
    parts = name.split(".")
    if not all(identifier(p) for p in parts):
        raise ValueError(f"invalid Lua declaration name: {name!r}")
    return parts


def annotation(entry: dict) -> str:
    atoms = entry["type"].split("|")
    typ = [TYPE[a] for a in atoms]  # a new metadata type must be reviewed, not guessed
    if entry.get("units") == "64-bit model key":
        typ = ["VimpModelKey" if t == "integer" else t for t in typ]
    return "|".join(typ)


def describe(lines: list[str], text: str):
    if text:
        lines.append(f"--- {clean(text)}")


def declared_function(name: str, item: dict) -> list[str]:
    names = []
    lines: list[str] = []
    describe(lines, item["summary"])
    describe(lines, item.get("notes", ""))
    if name == "CreateVehicle":
        # A vector shifts the plate into the Z slot. FiveM scripts can still pass networking flags instead.
        lines.extend([
            "---@overload fun(model: VimpModelKey|string, pos: VimpVector3, heading?: number, plate?: string): integer",
            "---@overload fun(model: VimpModelKey|string, pos: VimpVector3, heading: number, isNetwork: boolean, netMissionEntity?: boolean): integer",
            "---@overload fun(model: VimpModelKey|string, x: number, y: number, z: number, heading: number, isNetwork: boolean, netMissionEntity?: boolean): integer",
        ])
    for p in item["params"]:
        n = p["name"]
        if n != "..." and not identifier(n):
            n = f"arg{len(names) + 1}"
        if n in names:
            raise ValueError(f"duplicate parameter {n} in {name}")
        names.append(n)
        opt = "?" if p.get("optional") and n != "..." else ""
        lines.append(f"---@param {n}{opt} {annotation(p)} #{clean(p.get('desc', ''))}".rstrip("#"))
    for r in item["returns"]:
        typ = "VimpStateOwner" if name in ("Entity", "Player") else annotation(r)
        lines.append(f"---@return {typ} #{clean(r.get('desc', ''))}".rstrip("#"))
    return lines + [f"function {name}({', '.join(names)}) end", ""]


def exact_aliases() -> set[frozenset[str]]:
    """Recognize direct aliases in the Lua prelude rather than assuming grouped docs are the same ABI."""
    direct = set()
    for rel in ("server/src/prelude.lua", "server/src/prelude_compat.lua"):
        for a, b in re.findall(r"^[ \t]*([\w.]+)[ \t]*=[ \t]*([\w.]+)[ \t]*(?:--[^\n]*)?$", (ROOT / rel).read_text(encoding="utf-8"), re.M):
            direct.add(frozenset((a, b)))
    return direct


NATIVE_SLOT["k"] = "VimpModelKey"

def render_natives(claimed: set[str]) -> list[str]:
    db = {r["n"]: r for r in read_json("docs/natives-named.json")["natives"]}
    # Retain SDK docs for the earlier fishing aliases, now canonicalized as OBJECT.
    db["IsFishingRodFlag29Bit3Set"] = db["IsFishingRodStateBit3Set"]
    db["GetFishingRodLinkedEntity"] = db["GetFishingTackleEntity"]
    exposed = {name: (int(native, 16), result, slots)
               for name, native, result, slots in NATIVE.findall((ROOT / "client/natives_fivem.inc").read_text(encoding="utf-8"))}
    lines: list[str] = []
    lock_count = "GetNumBreakableVehicleLockObjects"
    if lock_count not in claimed:
        if exposed.get(lock_count) != (0xED2A9000E44053EB, "i", "e"):
            raise ValueError("unexpected vehicle lock count ABI")
        describe(lines, "Upper bound for breakable lock object indices. A slot may have no live object.")
        lines += ["---@param vehicle integer", "---@return integer", "function GetNumBreakableVehicleLockObjects(vehicle) end", ""]
    for name in NATIVE_SEED:
        rec = db[name]
        nid, result, slots = exposed[name]
        if nid != int(rec["id"], 16) or rec["c"] not in ("verified", "corroborated", "vimp"):
            raise ValueError(f"{name}: client/native metadata disagree or confidence changed")
        if name == "ChangePedComponent43Flag3" and name not in claimed:
            if slots != "eb" or result != "-":
                raise ValueError("unexpected ped component flag ABI")
            describe(lines, "Requires control of the ped. Changes bit 3 at +0x5C of component 0x20043, creating the component if absent.")
            lines += ["---@param ped VimpEntityHandle", "---@param enabled boolean", "function ChangePedComponent43Flag3(ped, enabled) end", ""]
            continue
        if name in claimed:
            continue  # documented scripting wrappers take priority over a runtime native
        if name in ("ApplyAllPedMeleeActionDisableFlags", "ClearAllPedMeleeActionDisableFlags"):
            if slots != "e" or result != "-":
                raise ValueError("unexpected ped melee ABI")
            describe(lines, "Requires control of the ped. Overwrites all 64 melee action disable flags, including existing choices. Clearing cannot restore the previous mask.")
            lines += ["---@param ped VimpEntityHandle", f"function {name}(ped) end", ""]
            continue
        if name.startswith(("HasModel", "IsModel", "RequestModel", "SetModel")) and not slots.startswith("h"):
            raise ValueError(f"{name}: expected a full-width model slot")
        if name == "DoesGravityWellExist":
            if slots != "ii" or result != "b":
                raise ValueError("unexpected gravity well ABI")
            describe(lines, "False before world readiness or for ID -1. Supply the original type hash and ID from CreateGravityWell.")
            lines += ["---@param typeHash integer", "---@param id integer", "---@return boolean", "function DoesGravityWellExist(typeHash, id) end", ""]
            continue
        override = rec.get("ov") or {}
        player_outputs = {
            "GetPlayerIdealAimTargetBone": ("ia", "player", "integer"),
            "GetPlayerCurrentFocusEntity": ("ia", "player", "VimpEntityHandle"),
            "HasPlayerDataEntryById": ("iia", "key,id", ""),
            "HasPlayerDataEntryByPair": ("iiia", "key,firstValue,secondValue", ""),
            "HasPlayerDataTrackEntry": ("iiia", "key,track,index", ""),
            "IsPlayerDataTableAvailable": ("a", "", ""),
        }
        if name in player_outputs:
            expected, params, output = player_outputs[name]
            if slots != expected or result != ("b" if output else "a"):
                raise ValueError(f"{name}: invalid player output ABI")
            args = params.split(",") if params else []
            lines += [f"---@param {arg} integer" for arg in args]
            lines.append("---@return boolean")
            if output:
                lines.append(f"---@return {output}")
            lines.extend([f"function {name}({', '.join(args)}) end", ""])
            continue
        if name == "HasEntityItemFlags":
            if slots != "ek" or result != "b":
                raise ValueError("unexpected entity item-mask ABI")
            describe(lines, override["summary"])
            describe(lines, override["notes"])
            lines += ["---@param entity VimpEntityHandle", "---@param mask integer", "---@return boolean",
                      "function HasEntityItemFlags(entity, mask) end", ""]
            continue
        if name == "GetPlayerCurrentFocusInfo":
            if slots != "ia" or result != "b":
                raise ValueError(f"{name}: invalid focus record ABI")
            lines += ["---@param player integer", "---@return boolean", "---@return VimpEntityHandle entity Zero when the record has no entity.",
                      "function GetPlayerCurrentFocusInfo(player) end", ""]
            continue
        if name == "GetCurrentPlayerScriptAreaOfType":
            if slots != "ai" or result != "b":
                raise ValueError(f"{name}: invalid area record ABI")
            lines += ["---@param areaType integer", "---@return boolean", "---@return integer id",
                      "---@return integer nameHash", "---@return integer type",
                      "function GetCurrentPlayerScriptAreaOfType(areaType) end", ""]
            continue
        if name == "GetObjectPathSamplePosition":
            if slots != "ef" or result != "a":
                raise ValueError(f"{name}: invalid object path sample ABI")
            lines += ["---Zero position can also indicate no path.", "---@param entity VimpEntityHandle",
                      "---@param sample number 0..100000", "---@return number x", "---@return number y",
                      "---@return number z", "function GetObjectPathSamplePosition(entity, sample) end", ""]
            continue
        if name == "CountEntitiesWithTag":
            if (slots, result) != ("iia", "h"):
                raise ValueError(f"{name}: tag counter ABI mismatch")
            lines += ["---Without callback. Mask 1 ped, 2 vehicle, 4 object, 8 other.",
                      "---@param tag integer", "---@param typeMask integer 1..15", "---@return integer count",
                      "function CountEntitiesWithTag(tag, typeMask) end", ""]
            continue
        if name == "GetCarriableObjectCarryType":
            if (slots, result) != ("e", "i"):
                raise ValueError(f"{name}: object carry ABI mismatch")
            lines += ["---Zero can also mean unavailable or not an object.", "---@param entity VimpEntityHandle",
                      "---@return integer carryType", "function GetCarriableObjectCarryType(entity) end", ""]
            continue
        if name in ("GetInteractionPointCoords", "GetInteractionPointTransform"):
            coords = name == "GetInteractionPointCoords"
            if slots != ("ei" if coords else "eib") or result != "b":
                raise ValueError(f"{name}: unexpected interaction input")
            lines += ["---@param entity VimpEntityHandle", "---@param pointHash integer"]
            if not coords:
                lines.append("---@param world boolean")
            lines.append("---@return boolean success")
            lines.extend("---@return number " + n for n in ("x","y","z","auxX","auxY","auxZ"))
            if coords:
                lines.append("---@return boolean specialVariant #Types 8/9. Other types return a zero auxiliary vector.")
            args = "entity, pointHash" if coords else "entity, pointHash, world"
            lines += [f"function {name}({args}) end", ""]
            continue
        if name in ("GetNormalizedScreenSizeOfEntity", "GetEntityItemStateByte"):
            if slots != "e" or result != "b":
                raise ValueError(f"{name}: expected an entity and host-owned output storage")
            lines += ["---@param entity VimpEntityHandle", "---@return boolean success"]
            if name == "GetNormalizedScreenSizeOfEntity":
                lines += ["---@return number width", "---@return number height"]
            else:
                lines += ["---@return integer state #Signed byte, -1 can also indicate success"]
            lines += [f"function {name}(entity) end", ""]
            continue
        if name == "GetLastEntityDamageBySource":
            if (slots, result) != ("eea", "f"):
                raise ValueError(f"{name}: damage source ABI mismatch")
            lines += ["---@param entity VimpEntityHandle", "---@param source VimpEntityHandle",
                      "---@return number amount", "---@return integer damageType",
                      "function GetLastEntityDamageBySource(entity, source) end", ""]
            continue
        if name == "GetFirstMatchingEntityDamageByType":
            if (slots, result) != ("ehi", "f"):
                raise ValueError(f"{name}: damage type ABI mismatch")
            lines += ["---First matching entry in forward history order. Zero maxAge disables filtering.",
                      "---@param entity VimpEntityHandle", "---@param damageType integer", "---@param maxAge integer",
                      "---@return number amount", "function GetFirstMatchingEntityDamageByType(entity, damageType, maxAge) end", ""]
            continue
        if name == "GetEntityLocalBoundingBox":
            if slots != "e" or result != "-":
                raise ValueError("unexpected bounding box inputs")
            lines += ["---@param entity VimpEntityHandle", "---@return boolean ok"]
            lines += ["---@return number " + axis for axis in ("minX", "minY", "minZ", "maxX", "maxY", "maxZ")]
            lines += ["function GetEntityLocalBoundingBox(entity) end", ""]
            continue
        if name == "ConfigureLocalPropTowFlag":
            if slots != "eb" or result != "-":
                raise ValueError("unexpected towing flag inputs")
            lines += ["---@param prop VimpEntityHandle", "---@param enabled boolean", "function ConfigureLocalPropTowFlag(prop, enabled) end", ""]
            continue
        if name == "FindClosestPointOnRoad":
            if result != "b" or slots != "ffff":
                raise ValueError("road projection inputs changed")
            lines += ["---Projects a point onto a nearby road link without extra flag or height filters.",
                      "---@param x number", "---@param y number", "---@param z number",
                      "---@param radius number #Greater than zero, at most 50",
                      "---@return boolean success", "---@return number x", "---@return number y",
                      "---@return number z", f"function {name}(x, y, z, radius) end", ""]
            continue
        if name == "GetRandomRoadNodeWithBit3":
            if result != "b" or slots != "ffffb":
                raise ValueError("random node inputs changed")
            lines += ["---Searches two-link nodes with bit 3 at +0x0c. Advances the engine random search cache.",
                      "---@param x number", "---@param y number", "---@param z number",
                      "---@param radius number #Greater than zero, at most 100",
                      "---@param requireZeroField boolean #Also require byte +0x2e to be zero",
                      "---@return boolean success", "---@return number x", "---@return number y",
                      "---@return number z", "---@return integer nodeId",
                      f"function {name}(x, y, z, radius, requireZeroField) end", ""]
            continue
        if name == "GetVehicleNodePosition":
            if slots != "ia" or result != "-":
                raise ValueError(f"{name}: expected a node id and a legacy output pointer")
            describe(lines, override["summary"])
            lines += ["---@overload fun(nodeId: integer, result: any)",
                      "---@param nodeId integer", "---@return number x",
                      "---@return number y", "---@return number z",
                      "function GetVehicleNodePosition(nodeId) end", ""]
            continue
        if name in ("GetVehicleNodeType", "GetCurrentLocalPathNodeType", "GetJunctionIdClosestToCoords"):
            params = {"GetVehicleNodeType": "nodeId", "GetCurrentLocalPathNodeType": "", "GetJunctionIdClosestToCoords": "x, y, z"}[name]
            if result != "b" or slots != ("i" if params == "nodeId" else "fff" if params else ""):
                raise ValueError(f"{name}: unexpected path input")
            if params == "nodeId":
                lines.append("---@param nodeId integer")
            elif params:
                lines.extend(f"---@param {axis} number" for axis in ("x", "y", "z"))
            lines += ["---@return boolean success", "---@return integer value #Node type or junction id, -1 on failure", f"function {name}({params}) end", ""]
            continue
        if name in ("GetStreetNameAtCoord", "GetVehicleNodeProperties"):
            street = name == "GetStreetNameAtCoord"
            if slots != "vaa" or result != ("-" if street else "b"):
                raise ValueError(f"{name}: expected a position and two outputs")
            lines += ["---Initialized gameplay. Coordinates must be finite and within +/-100000.",
                      "---@param x number", "---@param y number", "---@param z number"]
            lines += (["---@return integer streetHash", "---@return integer crossingHash"] if street else
                      ["---@return boolean found", "---@return integer nodeValue", "---@return integer flags"])
            lines += [f"function {name}(x, y, z) end", ""]
            continue
        if name == "GetSimulatedRouteCoordAndDirection":
            if slots != "if" or result != "-":
                raise ValueError("unexpected simulated route inputs")
            lines += ["--- Latest route created by this resource, up to 60 seconds after creation.",
                      "---@param route integer", "---@param fraction number # 0..1", "---@return boolean ok"]
            lines += ["---@return number " + axis for axis in ("x", "y", "z", "dirX", "dirY", "dirZ")]
            lines += ["function GetSimulatedRouteCoordAndDirection(route, fraction) end", ""]
            continue
        if name == "DoesPedPassFishingPositionCheck":
            if slots != "evf" or result != "b":
                raise ValueError("Unexpected fishing position ABI")
            lines += ["---Checks a position and angle against the ped fishing conditions. An active fishing task is optional.",
                      "---@param ped VimpEntityHandle", "---@param position vector3", "---@param angleRadians number",
                      "---@return boolean passes", "function DoesPedPassFishingPositionCheck(ped, position, angleRadians) end", ""]
            continue
        if name == "GetVehicleBounds":
            if slots != "e" or result != "-":
                raise ValueError("GetVehicleBounds: invalid signature")
            lines += ["---Vehicle-local bounds. Missing or degenerate bounds return false and zeros.",
                      "---@param vehicle VimpEntityHandle", "---@return boolean success",
                      "---@return number minX", "---@return number minY", "---@return number minZ",
                      "---@return number maxX", "---@return number maxY", "---@return number maxZ",
                      "function GetVehicleBounds(vehicle) end", ""]
            continue
        if name == "IsPedComponent32Byte18Bit6Set":
            if slots != "e" or result != "b":
                raise ValueError("unexpected ped component flag ABI")
            describe(lines, "Reads ped component slot 32, byte offset 18, bit 6. Missing data returns false. Vehicle occupancy is unproven.")
            lines += ["---@param ped VimpEntityHandle", "---@return boolean", "function IsPedComponent32Byte18Bit6Set(ped) end", ""]
            continue
        if name in ("ApplyTowArmFlag123", "ApplyTowArmFlag125", "ApplyTrainFlag9"):
            if slots != "eb" or result != "-":
                raise ValueError(f"{name}: invalid vehicle flag ABI")
            describe(lines, "Sets the indicated flag on a currently owned vehicle with the matching component. No gameplay effect is guaranteed.")
            lines += ["---@param vehicle VimpEntityHandle", "---@param enabled boolean", f"function {name}(vehicle, enabled) end", ""]
            continue
        if name in ("IsPedInteractionFlag244Set", "IsPedInteractionFlag245Set"):
            if slots != "e" or result != "b":
                raise ValueError(f"{name}: invalid ped flag ABI")
            describe(lines, "Reads a ped flag used in interaction checks. A missing ped or component returns false.")
            lines += ["---@param ped VimpEntityHandle", "---@return boolean", f"function {name}(ped) end", ""]
            continue
        if name == "GetAllVehicleTags":
            if slots != "ea" or result != "-":
                raise ValueError(f"{name}: invalid tag output ABI")
            describe(lines, override["summary"])
            lines += ["---@param vehicle VimpEntityHandle", "---@return integer[]", "function GetAllVehicleTags(vehicle) end", ""]
            continue
        if name in ("GetObjectEffectParamWord", "GetObjectEffectParamFloat", "TryGetObjectGuidWords"):
            guid = name == "TryGetObjectGuidWords"
            if result != "b" or slots != ("ea" if guid else "eiia"):
                raise ValueError(f"{name}: invalid effect or identifier ABI")
            lines.append("---@param entity VimpEntityHandle")
            if guid:
                lines += ["---@return boolean, integer, integer, integer, integer",
                          "function TryGetObjectGuidWords(entity) end", ""]
            else:
                value = "integer" if name == "GetObjectEffectParamWord" else "number"
                lines += ["---@param groupHash integer", "---@param nameHash integer",
                          f"---@return boolean, {value}", f"function {name}(entity, groupHash, nameHash) end", ""]
            continue
        if name == "IsRequestHandleValid":
            if slots != "ki" or result != "b":
                raise ValueError("unexpected ped request handle ABI")
            describe(lines, "Checks a packed 64-bit request ID and token with a 32-bit kind. A valid request need not be loaded.")
            lines += ["---@param idAndToken integer", "---@param kind integer", "---@return boolean", "function IsRequestHandleValid(idAndToken, kind) end", ""]
            continue
        if name in ("GetShopTypesForVehicleItem", "GetShopTypesForModItem"):
            if slots != "ia" or result != "-":
                raise ValueError(f"{name}: invalid bounded shop-type array ABI")
            describe(lines, override.get("summary", "Returns configured shop-type indices."))
            lines += ["---@param item integer", "---@return integer[]", f"function {name}(item) end", ""]
            continue
        if name in ("SetPedAiScalar184", "SetPedComponent43Mode1C8"):
            scalar = name == "SetPedAiScalar184"
            if slots != ("ef" if scalar else "ei") or result != "-":
                raise ValueError("unexpected ped behavior ABI")
            describe(lines, "Requires authority over the ped. " + ("Sets AI field +0x184 to a finite value in [0, 1]." if scalar else "Sets +0x1C8 on component 0x20043, creating it if absent. Only 2, 3 and 4 are supported."))
            lines += ["---@param ped VimpEntityHandle", "---@param value number" if scalar else "---@param value 2|3|4", f"function {name}(ped, value) end", ""]
            continue
        if name in ("DoesVehicleHaveAllTags", "DoesVehicleHaveAnyTag"):
            if slots != "ea" or result != "b":
                raise ValueError(f"{name}: invalid checked tag-array ABI")
            describe(lines, override.get("summary", "Checks vehicle tags."))
            lines += ["---@overload fun(vehicle: VimpEntityHandle, ...: integer): boolean",
                      "---@param vehicle VimpEntityHandle", "---@param tags integer[]",
                      "---@return boolean", f"function {name}(vehicle, tags) end", ""]
            continue
        if name == "GetObjectModelExtensionHash":
            if slots != "a" or result != "i":
                raise ValueError(f"{name}: invalid object reference ABI")
            lines += ["---@param entity VimpEntityHandle", "---@return integer",
                      "function GetObjectModelExtensionHash(entity) end", ""]
            continue
        if name in ("ApplyPedComponent47Override4", "ClearPedComponent47Override4"):
            apply = name == "ApplyPedComponent47Override4"
            if slots != ("eb" if apply else "e") or result != "-":
                raise ValueError("unexpected ped override ABI")
            describe(lines, "Requires control of the ped. " + ("Installs override 4 on component 0x47. False is an active override." if apply else "Removes override 4 on component 0x47, leaving its stored value inactive."))
            lines.append("---@param ped VimpEntityHandle")
            if apply:
                lines.append("---@param enabled boolean")
            lines.extend([f"function {name}({('ped, enabled' if apply else 'ped')}) end", ""])
            continue
        if name in ("DoesVehicleModelHaveAllTags", "DoesVehicleModelHaveAnyTag"):
            if slots != "ka" or result != "b":
                raise ValueError(f"{name}: invalid checked tag-array ABI")
            describe(lines, override.get("summary", "Checks model tags."))
            lines += ["---@overload fun(model: integer, ...: integer): boolean",
                      "---@param model integer", "---@param tags integer[]",
                      "---@return boolean", f"function {name}(model, tags) end", ""]
            continue
        if name == "IsPedMotionFlagSet2Bit1":
            if slots != "e" or result != "b":
                raise ValueError("unexpected ped motion flag ABI")
            describe(lines, "Reads motion flag group 2, relative bit 1. Missing ped or motion data returns false.")
            lines += ["---@param ped VimpEntityHandle", "---@return boolean", "function IsPedMotionFlagSet2Bit1(ped) end", ""]
            continue
        if name == "ApplyLocalPlayerSpecialAbilityParams":
            if slots != "eia" or result != "-":
                raise ValueError(f"{name}: invalid special ability ABI")
            lines += ["--- Local slot zero only. Accepts (2.8, 0.125) or (-1, 0.5). Negative fields are unchanged.",
                      "---@param first number", "---@param second number",
                      "function ApplyLocalPlayerSpecialAbilityParams(first, second) end", ""]
            continue
        params = override.get("params", [])[:len(slots)]
        names = []
        describe(lines, override.get("summary", "") or f"Client native from the runtime catalogue ({rec['c']}).")
        for i, slot in enumerate(slots):
            param = params[i] if i < len(params) else {}
            n = param.get("name", "model" if slot == "h" else f"arg{i + 1}")
            if not identifier(n):
                raise ValueError(f"{name}: invalid native parameter {n!r}")
            names.append(n)
            # The runtime marshals an omitted trailing boolean as false, as used by existing resources.
            opt = "?" if all(c == "b" for c in slots[i:]) else ""
            if name in ("ApplyLocalSpecialFocusSelector", "ConfigureLocalPlayerInfiniteBreath"):
                opt = ""
            lines.append(f"---@param {n}{opt} {NATIVE_SLOT[slot]}")
        if result != "-":
            lines.append(f"---@return {NATIVE_SLOT[result]}")
        lines.extend([f"function {name}({', '.join(names)}) end", ""])
    if exposed.get("IsLocalPlayerPropertyDd068f98State5Or6") != (0xC7F3EAEFAB7558ED, "b", ""):
        raise ValueError("Local player state alias ABI changed")
    lines += ["---Tests local ped property 0xDD068F98 for state 5 or 6. No arrest semantics assumed.", "---@return boolean", "function IsLocalPlayerPropertyDd068f98State5Or6() end", ""]
    bone_rotation = "GetEntityBoneEulerRotation"
    if bone_rotation not in claimed:
        if exposed.get(bone_rotation) != (0x8D09B8C0C54C5889, "v", "eibi"):
            raise ValueError("unexpected entity bone rotation ABI")
        describe(lines, "Gets three Euler rotation components for an entity bone. The frame and units are unverified.")
        lines += [
            "---@param entity VimpEntityHandle",
            "---@param boneIndex integer",
            "---@param alternatePose boolean",
            "---@param rotationOrder integer",
            "---@return VimpVector3",
            "function GetEntityBoneEulerRotation(entity, boneIndex, alternatePose, rotationOrder) end",
            "",
        ]
    if exposed.get("SetMaxWantedScore") != (0xEA51341D15921F32, "-", "i"):
        raise ValueError("Wanted score ABI changed")
    lines += ["---Sets the maximum wanted score. Negative restores the default.", "---@param score integer", "function SetMaxWantedScore(score) end", ""]
    return lines


def generate(api: dict) -> dict[str, str]:
    aliases = exact_aliases()
    declare: dict[str, dict[str, list[str]]] = {side: {} for side in SIDE}
    special = {"GlobalState": "VimpStateBag", "LocalPlayer": "VimpStateOwner", "exports": "VimpExports"}
    for item in api["cfx"]:
        side = item["side"]
        name = item["name"]
        if name == "GetEntityModel":
            # CFX docs group the client wrapper; prelude_compat.lua also exposes the
            # server's authoritative model key (script.rs converts it to i64, not i32).
            side = "shared"
        ns = declare[side]
        for n in [name, *item.get("aliases", [])]:
            name_parts(n)
            if n in ns:
                raise ValueError(f"{side}: duplicate declaration of {n}")
            if n in special:
                ns[n] = [f"--- {clean(item['summary'])}", f"---@type {special[n]}", f"{n} = {{}}", ""]
            elif n == name or (name not in AUDIO_AND_CODEC_ALIASES and frozenset((n, name)) in aliases):
                ns[n] = declared_function(n, item)
            else:
                # Some reference groups list distinctly-shaped helpers or compatibility
                # stubs. They get name completion but no invented parameter/return type.
                ns[n] = [f"--- Documented with {name}; this alias has no separate typed signature.",
                         "---@type function", f"{n} = function(...) end", ""]
    for side in ("client", "server"):
        if set(declare[side]) & set(declare["shared"]):
            raise ValueError(f"{side} duplicates shared declarations")
    header = ["---@meta _", "--- Generated by tools/gen_luals_sdk.py. Editor metadata only; never run as a resource.", ""]
    output = {}
    for side in SIDE:
        default_names = {name.split(".")[0] for name in declare[side] if "." in name}
        lines = list(header)
        if side == "shared":
            lines.extend([COMMON, "", "--- Script event source, or nil outside a sourced callback.",
                          "---@type integer|nil", "source = nil", ""])
        # Namespace initializers live only where first needed. The libraries are
        # used together on the client/server; do not erase Citizen's other methods.
        if side != "shared":
            default_names -= {name.split(".")[0] for name in declare["shared"] if "." in name}
        lines.extend(f"{n} = {{}}" for n in sorted(default_names))
        if default_names:
            lines.append("")
        for name in sorted(declare[side]):
            lines.extend(declare[side][name])
        if side == "client":
            lines.extend(["--- Client runtime catalogue seed. Game-native names: ScriptHook VI NativeDB",
                          "--- (CC BY 4.0, https://github.com/modpapi/scripthook-vi).",
                          "--- Adapted here to VI:MP Lua ABI and editor annotations.", ""])
            lines.extend(render_natives(set(declare[side]) | set(declare["shared"])))
        output[side] = "\n".join(lines).rstrip() + "\n"
    return output


def undocumented(api: dict) -> list[str]:
    missing = set(check_cfx_coverage(api, load_prelude_globals()))
    # These legacy gaps predate the editor SDK. This is a baseline, not a
    # promise about their sides/signatures. Newly exposed globals require docs.
    known = set(read_json("tools/luals_sdk_baseline.json"))
    return sorted(missing - known)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="fail on stale generated files or new undocumented globals")
    args = parser.parse_args()
    api = read_json("tools/vimp_api_docs.json")
    missing = undocumented(api)
    if missing:
        parser.exit(1, f"Document new prelude globals in tools/vimp_api_docs.json: {', '.join(missing)}\n")
    stale = []
    for side, content in generate(api).items():
        path = OUTPUT / side / "vimp.lua"
        data = content.encode("utf-8")
        if args.check:
            if not path.is_file() or path.read_text(encoding="utf-8") != content:
                stale.append(path.relative_to(ROOT).as_posix())
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
    if stale:
        parser.exit(1, f"Regenerate stale LuaLS files (python3 tools/gen_luals_sdk.py): {', '.join(stale)}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
