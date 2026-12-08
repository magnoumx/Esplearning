/* Exact installed ROB RUN build used to refresh managed field offsets.
 * RVAs here are module-relative; file hashes pin the offline analysis inputs.
 * Runtime behavior and every native/Unity layout are not implied by this file.
 */
#ifndef ROBRUN_BUILD_CONFIG_H
#define ROBRUN_BUILD_CONFIG_H

#define RR_BUILD_STEAM_ID              27148287u
#define RR_BUILD_GAMEASSEMBLY_SIZE     0x09064000u
#define RR_BUILD_GAMEASSEMBLY_TIME     0x6B12E2A6u
#define RR_BUILD_GAMEASSEMBLY_SHA256   "31b8ae3934afb20fdc4d384633b746a7b7661c3c95eb72eb41b69321128ffcac"
#define RR_BUILD_METADATA_SHA256       "f71de97622ffa5d2d6a1b40eedcc58516ea52e45d8e76495968e77a3b666757b7"
#define RR_BUILD_UNITYPLAYER_SHA256    "410852b9efc50a720bba9b110930e7d1ab9dbb00f35499b4f84e3d1172f093f1"

/* UnityPlayer.dll .data RVA, not a runtime VA. The installed file has 13
 * RIP-relative code references to this slot and none to the old 0x2230768.
 * Its runtime contents and the native object layout remain unverified. */
#define RR_BUILD_UNITY_GOM_RVA         0x2277BB8u

/* The scene callback calls additional Unity/native methods whose RVAs and
 * layouts are not validated for this build. Never install its code patch by
 * merely enabling ESP. Enable only after an isolated camera-hook smoke test. */
#define RR_BUILD_SCENE_HOOK_VALIDATED  0u

/* Candidate managed method RVAs from the supplied SDK dump. The two patch
 * call sites have not been verified for this build and remain disabled. */
#define RR_BUILD_RVA_SET_PLAYER_ROTATION 0x00C3B7E0u
#define RR_BUILD_RVA_PLAYER_SET_LOOK     0x00C3BA20u
#define RR_BUILD_RVA_BRAIN_PUSH_CALL     0u
#define RR_BUILD_RVA_BRAIN_PUSH_STATE    0x00DD8090u
#define RR_BUILD_RVA_BRAIN_OUTPUT_CAMERA 0x00DD9D20u
#define RR_BUILD_RVA_CAMERA_GET_FOV      0x0624CD00u
#define RR_BUILD_RVA_CURSOR_ADD        0x000F20D70u
#define RR_BUILD_RVA_CURSOR_REMOVE     0x000F20DE0u
#define RR_BUILD_RVA_BATTLE_INPUT_GET   0x04567240u

#endif
