/* EmberNet: what Ember's xlive.dll tells the sidecar about the room (BUILD_PLAN §2 I6, frozen).
 * The sidecar resolves each function with GetProcAddress(GetModuleHandleW(L"xlive.dll"), "<name>"); when they are
 * missing (the game folder's own xlive.dll), it keeps the legacy forced-room behaviour. Plain C, so either side can
 * be built without the other's headers. */
#ifndef SFXT_EMBERNET_H
#define SFXT_EMBERNET_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
	int seat, gen, up, rttMs;      /* I1 seat 0..5 and generation 1..255; rttMs as the bridge's MEMBER (0xFFFF unknown) */
	unsigned ina;                  /* the member's IN_ADDR as the game sees it (network order: 00 00 g s+1) */
	unsigned long long xuid;
	char name[16];                 /* ASCII, NUL-terminated */
} EmberNetMember;

#define EMBERNET_VERSION 1

int __cdecl EmberNet_Version(void);                                       /* EMBERNET_VERSION */
int __cdecl EmberNet_Self(EmberNetMember* out);                           /* 1 = seated, 0 = no seat yet */
int __cdecl EmberNet_Members(EmberNetMember* out, int max);               /* count, self included */
int __cdecl EmberNet_SendLine(int seat /* -1 = all others */, const char* utf8);   /* 0 ok */
int __cdecl EmberNet_PollLine(int* fromSeat, char* buf, int cap);         /* 1 = got one, 0 = none */
int __cdecl EmberNet_PortBase(void);                                      /* B (BUILD_PLAN I4) */
int __cdecl EmberNet_SessionStarts(void);                                 /* XSessionStart count on the current session */
/* HOOKS (I6 addition, optional: the sidecar resolves it on its own and goes without it): a guest accepts an invite to the
 * room host's session. 1 = posted (XN_LIVE_INVITE_ACCEPTED), 0 = not yet (no session of seat 0 cached: ask again),
 * -1 = never here (no seat, or this is the room host). */
int __cdecl EmberNet_AcceptRoomInvite(void);
/* NAME (I6 addition, optional like HOOKS): the player name from Settings, for the game's sign-in answers (XUserGetName)
 * and the HELLO of the next room's bridge; the XUID stays (I1). Printable ASCII, cut to 15. 1 = the name now, 0 = kept
 * (SFXT_NAME holds it), -1 = before XLiveInitializeEx (ask again). */
int __cdecl EmberNet_SetName(const char* name);

/* The same functions as the sidecar holds them after GetProcAddress. */
typedef int(__cdecl* EmberNet_VersionFn)(void);
typedef int(__cdecl* EmberNet_SelfFn)(EmberNetMember* out);
typedef int(__cdecl* EmberNet_MembersFn)(EmberNetMember* out, int max);
typedef int(__cdecl* EmberNet_SendLineFn)(int seat, const char* utf8);
typedef int(__cdecl* EmberNet_PollLineFn)(int* fromSeat, char* buf, int cap);
typedef int(__cdecl* EmberNet_PortBaseFn)(void);
typedef int(__cdecl* EmberNet_SessionStartsFn)(void);
typedef int(__cdecl* EmberNet_AcceptRoomInviteFn)(void);
typedef int(__cdecl* EmberNet_SetNameFn)(const char* name);

#ifdef __cplusplus
}
#endif

#endif /* SFXT_EMBERNET_H */
