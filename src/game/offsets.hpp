#pragma once

#include "core/types.hpp"

// Offsets inside the game's objects: struct members, array strides, sizes, vtable slots and table
// indices, the same in every supported build. Main-binary addresses stay per-build in builds.hpp.
namespace gz::game::off {

// --- Actor manager ------------------------------------------------------------------------------
// A tree of entries, each holding an actor and a chain of entries with the same key.
inline constexpr u32 kActorMgrRoot = 0x38;
inline constexpr u32 kActorNodeLeft = 0x00;
inline constexpr u32 kActorNodeRight = 0x08;
inline constexpr u32 kActorEntryNode = 0x08;  // the tree node's place in its entry
inline constexpr u32 kActorEntryActor = 0x28;
inline constexpr u32 kActorEntryNextDup = 0x38;
inline constexpr u32 kActorEntrySize = 0x40;

// --- Actor handles ------------------------------------------------------------------------------
// An actor's slot in the actor table, and a handle (ActorLink: vtable, slot, id) naming it.
inline constexpr u32 kHandleEntryActor = 0x40;
inline constexpr u32 kHandleEntryId = 0x48;  // u32 generation
inline constexpr u32 kHandleEntry = 0x08;
inline constexpr u32 kHandleId = 0x10;  // u32, -1 for none
inline constexpr u32 kHandleSize = 0x14;

// --- Actor --------------------------------------------------------------------------------------
inline constexpr u32 kActorStatus = 0x08;  // status object; its kStatusLife is the life component
inline constexpr u32 kStatusLife = 0x6A0;
inline constexpr u32 kActorId = 0x18;
inline constexpr u32 kActorName = 0x20;   // pointer to its name (a C string)
inline constexpr u32 kActorState = 0x2C;  // u32 lifecycle state
inline constexpr u32 kActorHandleEntry = 0x1B0;  // its actor table slot
inline constexpr u32 kActorPackName = 0x260;     // Gyaml name
inline constexpr u32 kActorComponents = 0x270;   // component table pointer
inline constexpr u32 kActorHomePos = 0x2EC;      // Vec3
inline constexpr u32 kActorPos = 0x31C;          // Vec3 position (the feet)
inline constexpr u32 kActorRot = 0x328;          // 3x3 f32 rotation (row-major)
inline constexpr u32 kActorFacingX = 0x330;      // f32, rot[2]
inline constexpr u32 kActorFacingZ = 0x348;      // f32, rot[8]
inline constexpr u32 kActorForcePos = 0x358;
inline constexpr u32 kLinkVelocity = 0x388;  // Vec3, units a second
inline constexpr u32 kActorModelBox = 0x3B8;  // min xyz, max xyz in its own axes
inline constexpr u32 kActorPreActor = 0x3D8;
inline constexpr u32 kActorFlags = 0x4A8;
inline constexpr u32 kActorHomeFlags = 0x519;  // u8; bit 1: home is the physics controller's

inline constexpr u32 kPreActorInstanceId = 0x88;  // u64
inline constexpr u32 kPreActorDynamic = 0xB0;     // Byml file
inline constexpr u32 kPreActorDynamicNode = 0xB8; // u32 node offset in the file
inline constexpr u32 kPreActorDynamicType = 0xBC; // u32 node type

// --- Component table: [actor+kActorComponents] + slot ------------------------------------------
inline constexpr u32 kCompBlackboard = 0x00;  // its kBbHolderBb is the actor's own blackboard
inline constexpr u32 kCompModelHolder = 0x08;  // vtable slot kModelGetterSlot gives the model
inline constexpr u32 kCompVis = 0x10;
inline constexpr u32 kCompAnim = 0x40;
inline constexpr u32 kCompAi = 0x48;
inline constexpr u32 kCompPhysics = 0x50;
inline constexpr u32 kCompParamTable = 0xA8;
inline constexpr u32 kCompSender = 0x160;  // attention sender
inline constexpr u32 kCompBsa = 0x188;     // action component
inline constexpr u32 kCompDeath = 0x1C0;
inline constexpr u32 kCompModel = 0x260;
inline constexpr u32 kCompBase = 0x2B8;  // life / hit / fall
inline constexpr u32 kCompLiftable = 0x2C0;
inline constexpr u32 kCompLifter = 0x2C8;
inline constexpr u32 kCompPlayer = 0x358;  // restart point, JS height, Nayru, ground flags
inline constexpr u32 kPlayerCameraComponent = 0x360;
inline constexpr u32 kCompQuadruped = 0x388;
inline constexpr u32 kCompRidable = 0x3A0;
inline constexpr u32 kCompBody = 0x3A8;  // its kBodyStanding
inline constexpr u32 kCompAiRecords = 0x3D8;
inline constexpr u32 kCompProbe = 0x460;  // ground-map probe
inline constexpr u32 kCompAttention = 0x578;

inline constexpr u32 kComponentActor = 0x18;  // a component's owner actor
inline constexpr u32 kParamValue = 0x08;      // a parameter object's s32
inline constexpr u32 kBodyStanding = 0x38;    // u32 1 while standing on a body

// --- Base (life / hit) component ----------------------------------------------------------------
inline constexpr u32 kLifeTimers = 0x230;  // pointer to the invincibility timers
inline constexpr u32 kBaseHitF0 = 0xF0;
inline constexpr u32 kBaseHitF4 = 0xF4;
inline constexpr u32 kBaseHitLevel = 0x2D1;  // u8 requested hit reaction (2 = small, 4 = huge)
inline constexpr u32 kBaseActor = 0x1340;
inline constexpr u32 kBaseFallOrig = 0x1898;
inline constexpr u32 kBaseFallDist = 0x189C;
inline constexpr u32 kLifeCurrent = 0x1C10;  // parameter object
inline constexpr u32 kLifeMax = 0x1C18;      // parameter object
inline constexpr u32 kLifeInvRing0 = 0x1C28;
inline constexpr u32 kLifeInvRing1 = 0x1C60;
inline constexpr u32 kLifeReadable = 0x1C78;  // end of the life fields read

// An invincibility ring.
inline constexpr u32 kRingData = 0x00;
inline constexpr u32 kRingCapacity = 0x08;
inline constexpr u32 kRingFirst = 0x0C;
inline constexpr u32 kRingCount = 0x10;

// The invincibility timers.
inline constexpr u32 kTimerSlots = 0x50;
inline constexpr u32 kTimerSlotSize = 0x10;
inline constexpr u32 kTimerSlotCount = 4;

// --- Player component ---------------------------------------------------------------------------
inline constexpr u32 kPlayerZrItem = 0x7D0;    // i32 item on ZR (-1 none)
inline constexpr u32 kPlayerHeldKind = 0x7D8;  // i32 item in hand
inline constexpr u32 kPlayerLiftFlags = 0xE40;
inline constexpr u32 kPlayerOnGround = 0x13D0;  // u32 ground flags; bit 0 on the ground
inline constexpr u32 kPlayerNayruLeft = 0x1634;   // f32 frames left
inline constexpr u32 kPlayerNayruTotal = 0x1638;  // f32
inline constexpr u32 kPlayerNayruMark = 0x163C;   // f32, -1.0 whenever it's set or reset
inline constexpr u32 kPlayerRestart = 0x18A4;
inline constexpr u32 kPlayerFallOrig = 0x18D4;
inline constexpr u32 kPlayerFallPeak = 0x18E0;
inline constexpr u32 kPlayerJsHeight = 0x18E8;  // f32
inline constexpr u32 kPlayerFallDist = 0x190C;
inline constexpr u32 kPlayerVoidOut = 0x191C;  // u32 the void-out's kind; 0 = none
inline constexpr u32 kPlayerForcedRestart = 0x1948;  // f32, NaN unless an area sensor forces the point
inline constexpr u32 kPlayerMagic = 0x1B78;    // inline magic object
inline constexpr u32 kPlayerLockState = 0x1C74;  // i32, 2 with a target, 3 without

inline constexpr u32 kMagicHashes = 0x38;
inline constexpr u32 kMagicValue = 0x44;
inline constexpr u32 kMagicSize = 0x48;

// --- Ground-map probe component (FINDINGS 9.8) --------------------------------------------------
inline constexpr u32 kProbeOwner = 0xA0;
inline constexpr u32 kProbeFlags = 0xA8;
inline constexpr u32 kProbePos = 0xE0;      // Vec3 live query origin
inline constexpr u32 kProbeAabbMax = 0xEC;  // ground map box
inline constexpr u32 kProbeAabbMin = 0xF8;
inline constexpr u32 kProbeAPoint = 0x360;
inline constexpr u32 kProbeAHit = 0x37C;
inline constexpr u32 kProbeCRecords = 0x950;
inline constexpr u32 kProbeCRecBytes = 0x240;
inline constexpr u32 kProbeCMaxLevel = 0xB90;
inline constexpr u32 kProbeCOrigin = 0xB94;
inline constexpr u32 kProbeCPoint = 0xBA0;  // Vec3 last contact point
inline constexpr u32 kProbeCCell = 0xBAC;
inline constexpr u32 kProbeCFace = 0xBB8;
inline constexpr u32 kProbeCHit = 0xBBC;  // u8 contact flag
inline constexpr u32 kProbeCExtraFlg = 0xBC0;
inline constexpr u32 kProbeCExtraCnt = 0xD48;
inline constexpr u32 kProbeCDist3 = 0x1158;
inline constexpr u32 kProbeCDist2 = 0x115C;  // f32 level distance to probe C's point
inline constexpr u32 kProbeCPhase = 0x1160;
inline constexpr u32 kProbeHeight = 0x1164;  // f32: x0.6 is probe A's cast start height
inline constexpr u32 kProbeMapSize = 0x1168;

inline constexpr u32 kProbeOwnerCfg = 0x150;
inline constexpr u32 kProbeCfgRayLen = 0x44;
inline constexpr u32 kProbeCfgReady = 0x65;

// --- Ground map: [[[main+phive_mgr_ptr]] + kPhiveMgrWorlds] + kPhiveGroundMap ---------------------
inline constexpr u32 kPhiveGroundMap = 0x170;
inline constexpr u32 kGroundListHead = 0x10;  // linked list of the loaded areas
inline constexpr u32 kGroundListFirst = 0x18;
inline constexpr u32 kGroundNodeOffset = 0x24;  // i32: where the list node sits in an area
inline constexpr u32 kGroundNodeNext = 0x08;
inline constexpr u32 kGroundAreaHolder = 0x90;
inline constexpr u32 kGroundHolderCount = 0x28;   // i32
inline constexpr u32 kGroundHolderChunks = 0x30;  // pointers to the chunks
// A chunk: origin (3 x i32) at +0, then per level a record block and the node words.
inline constexpr u32 kGroundChunkRecords = 0x28;
inline constexpr u32 kGroundRecordsSize = 0x28;
inline constexpr u32 kGroundRecordsData = 0x10;
inline constexpr u32 kGroundRecordsBits = 0x18;
inline constexpr u32 kGroundRecordsFormat = 0x1C;
inline constexpr u32 kGroundChunkNodes = 0x168;
// Record formats (main + voxel_formats).
inline constexpr u32 kVoxelFormatSize = 0x74;
inline constexpr u32 kVoxelFormatCount = 7;  // a format past these reads as format 0
inline constexpr u32 kVoxelFormatPresent = 0x04;
inline constexpr u32 kVoxelFormatBit = 0x1C;

// --- Physics component --------------------------------------------------------------------------
inline constexpr u32 kPhysCtrl = 0x20;        // physics controller set
inline constexpr u32 kPhysCtrlHolder = 0x10;  // its controller holder
inline constexpr u32 kPhysCtrlHome = 0x180;   // its kPhysHomePos is the home position
inline constexpr u32 kPhysHomePos = 0x10;
inline constexpr u32 kPhysCtrlBody = 0x190;  // rigid body
inline constexpr u32 kHolderCct = 0x08;      // character controller property
inline constexpr u32 kHolderCount = 0x50;
inline constexpr u32 kHolderEntries = 0x58;

// Character controller property.
inline constexpr u32 kCctBody = 0x20;
inline constexpr u32 kCctWaterInfo = 0x38;
inline constexpr u32 kCctLists = 0x58;  // attached bodies: count / entries pairs
inline constexpr u32 kCctListFirst = 0x10;
inline constexpr u32 kCctListLast = 0x50;
inline constexpr u32 kCctListStride = 0x10;
inline constexpr u32 kCctListEntries = 0x08;  // after its count
inline constexpr u32 kCctResults = 0x48;  // ground results
inline constexpr u32 kCctResultEntries = 0x40;  // pointers, by kCctResultSlot
inline constexpr u32 kCctResultSlot = 0x58;     // u32 the current one (< 3)
inline constexpr u32 kCctResultState = 0x10;    // u32 0 on the ground
inline constexpr u32 kCctVtSetPosition = 0xE8;
inline constexpr u32 kCctVtSetRotation = 0x110;

inline constexpr u32 kWaterInfoDepth = 0x120;  // f32
inline constexpr u32 kWaterInfoFlag = 0x190;   // u8
inline constexpr u32 kWaterInfoFlags = 0x1D0;  // u16

inline constexpr u32 kRigidBodyY = 0x9C;  // f32
inline constexpr u32 kRigidBodyWater = 0x210;
inline constexpr u32 kBodyWaterHeight = 0x38;  // f32
inline constexpr u32 kBodyWaterF78 = 0x78;     // f32

// --- Phive body: the game's object for a Havok body -----------------------------------------------
inline constexpr u32 kPhiveBodyRequest = 0x60;  // pending request
inline constexpr u32 kPhiveBodyState = 0x70;    // u64 flags
inline constexpr u32 kPhiveBodyId = 0x78;       // u64: bits 0..23 the hknp body index
inline constexpr u32 kPhiveBodyVelocity = 0xE0;  // Vec3
inline constexpr u32 kPhiveBodyActorRef = 0x108;  // its kActorRefActor is the actor
inline constexpr u32 kActorRefActor = 0x08;
inline constexpr u32 kPhiveBodyHitMask = 0x120;
inline constexpr u32 kPhiveBodyLayer = 0x150;
inline constexpr u32 kPhiveBodyContacts = 0x158;
inline constexpr u32 kPhiveLayerId = 0x08;      // low five bits
inline constexpr u32 kPhiveLayerNumber = 0x0C;  // shared by all of an actor's bodies

inline constexpr u32 kBodyReqVelocity = 0x3C;  // Vec3
inline constexpr u32 kBodyReqOn = 0x84;
inline constexpr u32 kBodyReqNoHit = 0xF8;
inline constexpr u32 kBodyReqFlags = 0x100;

// --- Phive manager and Havok worlds: [[main+phive_mgr_ptr]] ---------------------------------------
inline constexpr u32 kPhiveMgrRaycast = 0x18;
inline constexpr u32 kPhiveRaycastReady = 0x48;
inline constexpr u32 kPhiveMgrWorlds = 0xC0;
inline constexpr u32 kPhiveWorldsWrap = 0xC8;  // + 8 * world index
inline constexpr u32 kPhiveWrapWorld = 0xE0;

inline constexpr u32 kHknpWorldBodies = 0x48;  // block pointers
inline constexpr u32 kHknpWorldBodyCap = 0x130;
inline constexpr u32 kHknpWorldMotions = 0x708;  // block pointers
inline constexpr u32 kHknpWorldMotionCap = 0x798;
inline constexpr u32 kHknpBodiesPerBlock = 42;
inline constexpr u32 kHknpBodySize = 0xC0;
inline constexpr u32 kHknpMotionsPerBlock = 64;
inline constexpr u32 kHknpMotionSize = 0x80;

inline constexpr u32 kHknpBodyPos = 0x30;
inline constexpr u32 kHknpBodyFlags = 0x50;
inline constexpr u32 kHknpBodyAabbMax = 0x60;  // FLT_MAX while out of the world
inline constexpr u32 kHknpBodyShape = 0x78;
inline constexpr u32 kHknpBodyMotion = 0x80;
inline constexpr u32 kHknpBodyOwner = 0xB8;  // its phive body

inline constexpr u32 kHknpMotionRecord = 0x10;
inline constexpr u32 kHknpMotionBodyId = 0x60;

// Motion record: position doubles, then the 48-byte motion state.
inline constexpr u32 kMotionRecPosSize = 24;
inline constexpr u32 kMotionRecRequestedVel = 0x24;  // (z, x, y) floats
inline constexpr u32 kMotionRecTurn = 0x34;
inline constexpr u32 kMotionRecCollidedVel = 0x3C;  // (z, x, y) floats
inline constexpr u32 kMotionRecSize = 0x48;

// hknpConvexShape: arrays at the field's own address plus its value.
inline constexpr u32 kShapeSize = 0x08;
inline constexpr u32 kShapePoints = 0x38;  // 12 bytes each; count at +4
inline constexpr u32 kShapeFaces = 0x48;
inline constexpr u32 kShapeIndices = 0x50;
inline constexpr u32 kShapeRadius = 0x68;

// --- Ragdoll controller (ragdoll_controller) ------------------------------------------------------
inline constexpr u32 kRagdollList = 0x40;
inline constexpr u32 kRagdollReaction = 0x17C;  // u32 the reaction on (1 Rolling, 2 DownLand, ...)
inline constexpr u32 kRagdollState = 0x188;     // u32 the ragdoll's mode
inline constexpr u32 kRagdollBoneCount = 0x60;
inline constexpr u32 kRagdollBones = 0x68;
inline constexpr u32 kRagdollBoneSize = 0x138;
inline constexpr u32 kRagdollBoneBody = 0x38;

// --- AI: AIComponent, controllers, units, nodes -------------------------------------------------
inline constexpr u32 kAiCompCtrlSet = 0x28;
inline constexpr u32 kAiSetEntries = 0x08;  // holder pointers; count at +0
inline constexpr u32 kAiHolderCtrl = 0x18;  // a controller holder's controller
inline constexpr u32 kAiCtrlUnitCount = 0x18;
inline constexpr u32 kAiCtrlUnits = 0x20;  // unit slots, kAiSlotSize each
inline constexpr u32 kAiCtrlDefCount = 0x168;
inline constexpr u32 kAiCtrlDefs = 0x170;
inline constexpr u32 kAiCtrlDefsMax = 0x15E;
inline constexpr u32 kAiCtrlActor = 0x1F0;
inline constexpr u32 kAiCtrlBlackboard = 0x1F8;
inline constexpr u32 kAiSlotSize = 0x18;
inline constexpr u32 kAiUnitCtrl = 0x08;
inline constexpr u32 kAiUnitDef = 0x10;
inline constexpr u32 kAiUnitBlackboard = 0x20;
inline constexpr u32 kAiUnitNodeCount = 0x28;
inline constexpr u32 kAiUnitNodes = 0x30;  // node slots, kAiSlotSize each
inline constexpr u32 kAiUnitIndexCount = 0x60;
inline constexpr u32 kAiUnitIndex = 0x68;  // node pointers by index
inline constexpr u32 kAiUnitActiveBits = 0x80;
inline constexpr u32 kAiUnitActive = 0x88;  // bitmap: a bit set when its node is left
inline constexpr u32 kAiNodeUnit = 0x08;
inline constexpr u32 kAiNodeFlags = 0x18;
inline constexpr u32 kAiNodeIndex = 0x1C;  // u16 index in its file
inline constexpr u32 kAiNodeStep = 0x1E;   // u8
inline constexpr u32 kAiNodeValue = 0x20;  // f32 counter or door timer; a camera action's state
inline constexpr u32 kAiNodeStepEnd = 0x58;  // u8
inline constexpr u32 kAiGenericLen = 0x2C;   // generic counter: its length
inline constexpr u32 kAiDoorRadius = 0x40;   // door close node: DoorRadius input pointer
inline constexpr u32 kAiFrameCountLen = 0x50;  // frame counter: pointer (low bits flags) to its length
inline constexpr u32 kAiDefFile = 0x10;
inline constexpr u32 kAinbFnOffset = 0x08;
inline constexpr u32 kAinbStringPool = 0x24;

// The Sequence scene component's controller holders.
inline constexpr u32 kSeqHolders = 0xE8;
inline constexpr u32 kSeqHolderList = 0x08;  // count at +0

// --- Blackboard ---------------------------------------------------------------------------------
// A table per type; each: names count, names, values count, values.
inline constexpr u32 kBbHolderBb = 0x10;
inline constexpr u32 kBbS32 = 0x98;
inline constexpr u32 kBbF32 = 0x110;
inline constexpr u32 kBbBool = 0x188;
inline constexpr u32 kBbVec3 = 0x200;
inline constexpr u32 kBbU32 = 0x548;
inline constexpr u32 kBbNameCount = 0x00;
inline constexpr u32 kBbNames = 0x08;
inline constexpr u32 kBbValueCount = 0x10;
inline constexpr u32 kBbValues = 0x18;
inline constexpr u32 kBbSize = 0x5A0;

// --- BSA (action) component ---------------------------------------------------------------------
inline constexpr u32 kBsaFlags = 0x24;  // bit 5 guard
inline constexpr u32 kBsaBrainVerb = 0x28;
inline constexpr u32 kBsaDt = 0x38;  // two f32 frame deltas
inline constexpr u32 kBsaCurVerb = 0x54;
inline constexpr u32 kBsaActionHolder = 0x1B0;
inline constexpr u32 kBsaHolderCtrl = 0x80;  // the action AI controller
inline constexpr u32 kBsaActionSlots = 0x1C0;  // action pointers: 0 main, 1 weapon
inline constexpr u32 kBsaVerbFlags = 0x4B0;  // kBsaVerbFlagsStride per verb
inline constexpr u32 kBsaVerbFlagsStride = 16;
inline constexpr u32 kBsaVerbFlagsByte = 9;
inline constexpr u32 kBsaVerbCount = 282;
inline constexpr u32 kBsaInterruptSlot = 0x3CD0;  // [[this]]: the InterruptSeq controller's holder

inline constexpr u32 kActionVerb = 0x28;
inline constexpr u32 kActionId = 0x4C;  // i32 id (40 Wait, 1 Walk, 57 Drawn...)
inline constexpr u32 kActionFlags = 0x7C;  // u8; bit 1 already requested this frame

// BSAComponent::setActionVerb request.
inline constexpr u32 kVerbReqSlot = 0x48;
inline constexpr u32 kVerbReqVerb = 0x4C;
inline constexpr u32 kVerbReqFlags = 0x50;
inline constexpr u32 kVerbReqSize = 0x60;

// --- Animation slots: [[[comps+kCompAnim]+kAnimNext]+kAnimNext] ----------------------------------
inline constexpr u32 kAnimNext = 0x18;
inline constexpr u32 kAnimSlotCount = 0x18;
inline constexpr u32 kAnimSlots = 0x20;
inline constexpr u32 kAnimSlotSize = 0x48;  // the slot object pointer first
inline constexpr u32 kAnimSlotHold = 0x58;  // slot object -> event hold
inline constexpr u32 kAnimHoldFlags = 0x40;
inline constexpr u32 kAnimBoneTable = 0x17198;  // slot object -> bone table
inline constexpr u32 kBoneTableInner = 0x08;
inline constexpr u32 kBoneInnerCap = 0x08;
inline constexpr u32 kBoneInnerFlags = 0x10;
inline constexpr u32 kBoneInnerBones = 0x28;

// --- Lifter -------------------------------------------------------------------------------------
inline constexpr u32 kLifterTargetLink = 0x1B0;  // ActorLink in the lifter's +0x1A8 holder
inline constexpr u32 kLifterState = 0x2B0;

// --- Model --------------------------------------------------------------------------------------
inline constexpr u32 kModelGetterSlot = 0xF8;  // model holder's vtable
inline constexpr u32 kModelPartCount = 0x20;
inline constexpr u32 kModelParts = 0x28;  // a part's skeleton is **parts[i]
inline constexpr u32 kSkeletonMatrixSlot = 0x78;  // (skeleton, mtx34* out, int bone)

inline constexpr u32 kModelAlpha = 0x80;
inline constexpr u32 kModelAlphaPrev = 0x84;
inline constexpr u32 kModelFadeStep = 0x11C;
inline constexpr u32 kModelDirtyFlags = 0x120;
inline constexpr u32 kModelFadeFlags = 0x128;
inline constexpr u32 kModelFadeActive = 0x134;
inline constexpr u32 kVisFadeFlags = 0xB0;

// --- Attention ----------------------------------------------------------------------------------
inline constexpr u32 kAttentionLockOn = 0x1A60;  // ZL's record (pointing back at kAttentionDoAction with none)
inline constexpr u32 kAttentionDoAction = 0x1A70;  // the A target's record
inline constexpr u32 kAttentionTargetActor = 0x08;  // a record's actor

inline constexpr u32 kSenderOff = 0x3C;  // a byte per DoActionType, non-zero when switched off
inline constexpr u32 kSenderSaved = 0xA8;
inline constexpr u32 kSenderReserved = 0xAC;
inline constexpr u32 kSenderAction = 0xB0;
inline constexpr u32 kSenderHandle = 0xB8;

// --- Parameter table (component kCompParamTable) ------------------------------------------------
inline constexpr u32 kParamTableCount = 0x30;
inline constexpr u32 kParamTableEntries = 0x38;
inline constexpr u32 kParamEntryHolder = 0x08;  // the entry's hash at +0
inline constexpr u32 kParamHolderParam = 0x150;

// SecurityGuardParam.
inline constexpr u32 kGuardAlertClose = 0x58;
inline constexpr u32 kGuardAlertUseCustomLos = 0xFD;
inline constexpr u32 kGuardCloseDark = 0x38;
inline constexpr u32 kGuardCloseLight = 0x3C;

// --- Horses -------------------------------------------------------------------------------------
inline constexpr u32 kHorseMgrOwned = 0x80;
inline constexpr u32 kQuadrupedBits = 0x2E8;
inline constexpr u32 kRidableLanding = 0x78;  // its vtable slot kLandingGetSlot gives the matrix
inline constexpr u32 kLandingGetSlot = 0x20;
inline constexpr u32 kLandingMatrix = 0x0C;  // 3 rows of 4 floats; NaN: none yet

// --- Link's AI records (component kCompAiRecords): a hash map --------------------------------------
inline constexpr u32 kAiRecBuckets = 0x20;
inline constexpr u32 kAiRecBucketCount = 0x2C;
inline constexpr u32 kAiRecBucketSize = 0x38;  // key at +0
inline constexpr u32 kAiRecBucketRecordCount = 0x08;
inline constexpr u32 kAiRecBucketRecords = 0x10;
inline constexpr u32 kAiRecRecordSize = 0xF8;

// The hookshot's record.
inline constexpr u32 kHookRecStart = 0xA0;   // Vec3: where the shot started (Link's hand)
inline constexpr u32 kHookRecTarget = 0xAC;  // Vec3: the spot the shot aimed at
inline constexpr u32 kHookRecActive = 0xD8;  // u8 1 while a shot runs
inline constexpr u32 kHookRecState = 0xDE;   // u8 0 idle, 2 flying out, 3 pulling, 4 coming back
inline constexpr u32 kHookRecReady = 0xE0;   // u8

// --- Event manager: [[main+event_mgr_ptr]] -------------------------------------------------------
inline constexpr u32 kEventMgrEvent = 0x68;  // the running event
inline constexpr u32 kEventMgrFlags = 0xB8;
inline constexpr u32 kEventMgrEventName = 0xC0;
inline constexpr u32 kEventMgrEventNameCap = 0xC8;
inline constexpr u32 kEventFlows = 0xEB8;  // flow list
inline constexpr u32 kEventEndRequested = 0xF24;
inline constexpr isize kFlowCount = -8;  // before the flow array
inline constexpr u32 kFlowName = 0x08;
inline constexpr u32 kFlowIndex = 0x60;
inline constexpr u32 kFlowPlayer = 0x220;
inline constexpr u32 kFlowFlags = 0x3B8;
inline constexpr u32 kFlowPlayerRequests = 0x28;
inline constexpr u32 kFlowPlayerState = 0x2C;
inline constexpr u32 kFlowPlayerVtSkip = 11 * 8;  // the flow player's skip request

inline constexpr u32 kEventStateRunning = 0x68;  // [main+event_state_ptr] + this

// Event request.
inline constexpr u32 kEventReqSize = 0x1B20;
inline constexpr u32 kEventReqParamsCap = 0x00;
inline constexpr u32 kEventReqParams = 0x08;
inline constexpr u32 kEventReqNParams = 0x10;
inline constexpr u32 kEventReqStarterMtx = 0x1918;  // Mat34
inline constexpr u32 kEventReqSubA = 0x1950;  // the starter actor's ActorLink
inline constexpr u32 kEventReqSubB = 0x1968;
inline constexpr u32 kEventReqName = 0x1A90;
inline constexpr u32 kEventParamSize = 0xC8;
inline constexpr u32 kEventParamType = 0x00;
inline constexpr u32 kEventParamName = 0x08;
inline constexpr u32 kEventParamValue = 0x98;
inline constexpr u32 kGameStringCap = 0x08;  // u32 after the char*

// --- UI -----------------------------------------------------------------------------------------
inline constexpr u32 kUiMgrScreenCount = 0x08;
inline constexpr u32 kUiMgrScreens = 0x10;  // screen pointers
inline constexpr u32 kUiScreenName = 0x178;   // name string pointer
inline constexpr u32 kUiScreenPhase = 0x1A4;
inline constexpr u32 kUiRefreshSlot = 0x310;  // vtable
inline constexpr u32 kHudDpadWidget = 0x330;
inline constexpr u32 kLoadListList = 0x2B0;  // the Load list screen's list (0: not built)
// Message window (UI screen "MessageDialog_00") fields (FINDINGS 9.48).
inline constexpr u32 kMsgDlgState = 0x2F8;    // u32: 12 closed, 2 typing, 3 waiting, 6 turning, 5/4 choice
inline constexpr u32 kMsgDlgCursor = 0x1AC;   // u32: choice cursor in the low byte
inline constexpr u32 kMsgDlgMessage = 0x4B8;  // char*: "EventFlowMsg/<file>:<label>"

// --- Camera -------------------------------------------------------------------------------------
inline constexpr u32 kCameraMgrCamera = 0x68;
inline constexpr u32 kCameraEye = 0x38;   // Vec3
inline constexpr u32 kCameraAt = 0x44;    // Vec3
inline constexpr u32 kCameraUp = 0x50;    // Vec3
inline constexpr u32 kCameraEyeD = 0x60;  // 3 x f64
inline constexpr u32 kCameraAtD = 0x78;   // 3 x f64
inline constexpr u32 kCameraNear = 0x128;
inline constexpr u32 kCameraFar = 0x12C;
inline constexpr u32 kCameraFovY = 0x130;
inline constexpr u32 kCameraAspect = 0x140;
inline constexpr u32 kCameraVtMatrixA = 4;  // vtable entry indices: the view matrix builders
inline constexpr u32 kCameraVtMatrixB = 11;

// The player camera holder's actor handle, and the camera component.
inline constexpr u32 kCameraHolderHandle = 0x38;
inline constexpr u32 kCameraFollowed = 0x38;     // the actor it follows
inline constexpr u32 kPlayerCameraState = 0x5B8;  // camera state block
inline constexpr u32 kCamStateBegin = 0x450;      // views: kCamStateViews of kCamStateViewSize
inline constexpr u32 kCamStateViewSize = 0x28;
inline constexpr u32 kCamStateViews = 5;
inline constexpr u32 kCamStateTurn = 0x7F0;
inline constexpr u32 kCamStateEnd = 0x914;
inline constexpr u32 kCameraActionState = kAiNodeValue;  // a camera action node's state

// --- Display object: [[main+disp_ptr]] ------------------------------------------------------------
inline constexpr u32 kDispPosition = 0x29C;  // Link's drawn position

// --- GameData manager ---------------------------------------------------------------------------
// Type tables: per type its table in the manager, an object's stride and its value.
inline constexpr u32 kGdBoolType = 0x08;
inline constexpr u32 kGdBoolStride = 0x18;
inline constexpr u32 kGdBoolValue = 0x16;
inline constexpr u32 kGdIntType = 0xC8;
inline constexpr u32 kGdIntStride = 0x28;
inline constexpr u32 kGdIntValue = 0x1C;
inline constexpr u32 kGdFloatType = 0x188;
inline constexpr u32 kGdFloatStride = 0x28;
inline constexpr u32 kGdFloatValue = 0x1C;
inline constexpr u32 kGdEnumType = 0x248;
inline constexpr u32 kGdEnumStride = 0x38;
inline constexpr u32 kGdEnumValue = 0x1C;
inline constexpr u32 kGdVec3Type = 0x3C8;
inline constexpr u32 kGdVec3Stride = 0x40;
inline constexpr u32 kGdVec3Value = 0x24;
inline constexpr u32 kGdStringType = 0x608;
inline constexpr u32 kGdStringStride = 0x108;
inline constexpr u32 kGdStringValue = 0x68;
inline constexpr u32 kGdUintType = 0x788;
inline constexpr u32 kGdUintStride = 0x28;
inline constexpr u32 kGdUintValue = 0x1C;
// Hash table of a type: (hash, object index) u32 pairs.
inline constexpr u32 kGdKeyIndex = 0x04;
inline constexpr u32 kGdKeySize = 0x08;
inline constexpr u32 kGdFieldResetBits = 0x08;
inline constexpr u32 kGdFieldSaveFile = 0x10;  // s32: -1 not saved

// Save files.
inline constexpr u32 kGdMgrFileCount = 0xCC0;
inline constexpr u32 kGdMgrFiles = 0xCC8;
inline constexpr u32 kGdMgrActiveSaves = 0xD0C;
inline constexpr u32 kGdMgrSyncBusy = 0xD10;
inline constexpr u32 kGdDescSize = 0x80;
inline constexpr u32 kGdDescBufSize = 0x50;
inline constexpr u32 kGdDescWritten = 0x58;
inline constexpr u32 kGdDescSaveBuf = 0x60;
inline constexpr u32 kGdDescFlags = 0x78;
inline constexpr u32 kGdDescLoadOk = 0x7A;

// --- Scene: [[main+scene_mgr_ptr]+kSceneMgrCurrent] ------------------------------------------------
inline constexpr u32 kSceneMgrCurrent = 0x1F0;
inline constexpr u32 kSceneCompCount = 0x50;
inline constexpr u32 kSceneComps = 0x58;  // component pointers
// Component indices.
inline constexpr u32 kSceneSequence = 0;
inline constexpr u32 kSceneAutoSave = 12;
inline constexpr u32 kSceneMinigame = 18;
inline constexpr u32 kSceneTimer = 19;
inline constexpr u32 kSceneWarpMgr = 22;

// AutoSaveMgr: slot A wins when valid; slot B is handed Link's restart point.
inline constexpr u32 kAutoSaveSlotB = 0x178;
inline constexpr u32 kAutoSaveSlotA = 0x198;
inline constexpr u32 kAutoSaveSlotSize = 0x14;
inline constexpr u32 kAutoSaveSlotYaw = 0x00;   // f32
inline constexpr u32 kAutoSaveSlotPos = 0x04;   // Vec3
inline constexpr u32 kAutoSaveSlotValid = 0x10; // u8
inline constexpr u32 kAutoSaveLinkState = 0x1DC;  // char[]

inline constexpr u32 kSafetyFlags = 0x50;
inline constexpr u32 kSafetyNameHash = 0x54;
inline constexpr u32 kWarpMgrListener = 0xB8;  // a listener's vtable

// --- World manager ------------------------------------------------------------------------------
inline constexpr u32 kWmClock = 0x578;
inline constexpr u32 kClockGetTimeSlot = 0x30;

// --- Pause manager ------------------------------------------------------------------------------
inline constexpr u32 kPauseMgrMasks = 0x30;  // 3 x u32
inline constexpr u32 kPauseTypeSize = 0x20;
inline constexpr u32 kPauseTypeId = 0x08;
inline constexpr u32 kPauseTypeMasks = 0x0C;  // 3 x u32
inline constexpr u32 kPauseTypeCount = 0x1C;

// --- ChallengeMgr (quests) ----------------------------------------------------------------------
inline constexpr u32 kQuestMgrReady = 0x70;
inline constexpr u32 kQuestMgrResync = 0x72;
inline constexpr u32 kQuestMgrSaveLoading = 0x73;
inline constexpr u32 kQuestMgrNoResync = 0x75;

// --- Equipment ----------------------------------------------------------------------------------
inline constexpr u32 kEquipOwnerComponent = 0x470;

// --- Audio (aal system) -------------------------------------------------------------------------
inline constexpr u32 kAalSysGroupMgr = 0x18;
inline constexpr u32 kAalGroupMgrReady = 0x08;
inline constexpr u32 kAalGroupMgrTableCount = 0x840;
inline constexpr u32 kAalGroupMgrTableEntries = 0x848;
inline constexpr u32 kAalGroupMgrSize = 0x850;
// Group table entry: u32 name CRC, then the group.
inline constexpr u32 kAalGroupEntryGroup = 0x08;
inline constexpr u32 kAalGroupEntrySize = 0x10;
inline constexpr u32 kAalGroupVtSetMute = 0x68;

// --- Save captions: [main+caption_mgr_ptr] --------------------------------------------------------
inline constexpr u32 kCapSize = 0x98;
inline constexpr u32 kCapListN0 = 0x08;  // s32: the entries of the normal slots (slot_00..05)
inline constexpr u32 kCapList0 = 0x10;   // Entry *[]
inline constexpr u32 kCapListN1 = 0x48;  // the Master Quest ones (slot_06..11)
inline constexpr u32 kCapList1 = 0x50;
inline constexpr u32 kCapEntryState = 0x00; // u8
inline constexpr u32 kCapEntrySlot = 0x04;  // s32: an entry's slot in its list (0..5)
inline constexpr u32 kCapEntrySize = 0x5A0;
inline constexpr u32 kCapLatest = 0x88;   // s32: the latest save's slot; -1: the newest caption's
inline constexpr u32 kCapState = 0x8C;    // u8: 0 empty, 1 reading, 2 sorting, 3 busy, 4 loaded
inline constexpr u32 kCapRequest = 0x8D;  // u8: bit 0, a load is asked for
inline constexpr u32 kCapExists = 0x8E;   // u8: a save is in the normal list
inline constexpr u32 kCapMqMode = 0x91;   // which six slots the menus show

}  // namespace gz::game::off
