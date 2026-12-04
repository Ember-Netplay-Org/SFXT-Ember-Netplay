# xlive.dll offline: what the port keeps

The port drops the game's own online mode: matches are offline Versus battles under GGPO, and rooms and transport belong to
the Ember library. `xlive.dll` shrinks to what SFTK.exe needs to boot and run offline. All 114 ordinals the exe imports
(`xlive-ordinals.txt`, `src/xlive/dll/Ordinals.inc`) still export and answer. `XLIVE_API.md` is the contract of the old online
xlive, kept for the evidence in it (call sites, layouts, what the game checks); where it and this page differ, this page is
what the code does.

## What is kept

| Part | Where | Notes |
| --- | --- | --- |
| Local user, notifications, handles, overlapped | `core/ApiUser.cxx`, `Notify`, `Overlapped`, `Identity`, `Context` | User 0 is signed in to LIVE from the first call; 1..3 are not. |
| Saves' data, DLC licences | `core/ApiProfile.cxx`, `PBuffer`, `ApiContent.cxx`, `Content` | Unchanged answers: the save envelope, the licence packs. |
| Guide, byte order, offline LIVE services | `core/ApiOffline.cxx` | Unchanged (the compat stub's answers). |
| Network and LIVE services, "not available" | `core/ApiNotAvailable.cxx` | New: the one file for every ordinal the old online code answered. |
| Log, crash misuse, data folder, one game, the sidecar's name | `Log`, `Crash`, `CrashDump.hxx`, `DataDir.hxx`, `OneGame.hxx`, `include/SidecarPlayerName.hxx` | Local only: nothing in xlive uploads. |
| Export table, bring-up, drop-in start | `dll/` | `Ordinals.inc` classes: I own answer, S fixed result, N not available. |

## The identity

One local user, the same on every PC: online XUID `kLocalXuid` (nonzero, in the online range: an online XUID of 0 ends the
game's DLC loader with no content), the offline XUID `1000100010001000` that the save path asks for (`XLIVE_API.md` 1.2:
saves stay where they are), and the player's name: the one Ember's rooms show, which the sidecar owns (`src/ember/PlayerName`:
the profile's display name in Ember's settings, or a test copy's own) and hands over through its export `SfxtPlayerName`
(`include/SidecarPlayerName.hxx`), asked once in `XLiveInitializeEx`; "Player" with no sidecar or no name. The game shows it
in the main menu's Battle Profile. Nothing reads the Windows user name, the machine GUID or the environment, and nothing
leaves the PC.

## The ordinals that were online

| Group | Ordinals | Answer | Why |
| --- | --- | --- | --- |
| Boot | 1 XWSAStartup, 2 XWSACleanup, 51 XNetStartup, 52 XNetCleanup | 0 (XWSAStartup writes version 2.2) | The game's boot does not go on if they fail. |
| Boot | 73 XNetGetTitleXnAddr, 75 XNetGetEthernetLinkStatus | flags 0x66 with a loopback XNADDR; 0x0B | Never PENDING (0): the game would ask again every tick. The flags are what every boot had. |
| XNet addresses | 57, 60 | WSAEINVAL, outputs zeroed | No peer exists. |
| XNet connections | 63, 65, 66 | 0, 0, CONNECT_STATUS_LOST | LOST ends a connect at once instead of after the game's 30 s timeout. |
| QoS | 69, 70, 71 | WSAENETDOWN (`*ppxnqos` null) | |
| QoS | 72 | 0 | Nothing was handed out. |
| XSockets | 3, 14 | INVALID_SOCKET | |
| XSockets | 4, 6, 7, 8, 10..13, 15, 18, 20, 22, 24 | SOCKET_ERROR | |
| XSockets | 27 | WSAENETDOWN | What every failed socket call leaves behind. |
| LIVE | 5300 and every XSession call (5317..5336), 5377 XUserFindUsers | ERROR_NOT_LOGGED_ON, in the XOVERLAPPED when there is one (the call returns 997) | A LIVE service while not signed in. XSessionCreate writes handle -1; searches write size 0. |
| LIVE | 5315 XInviteGetAcceptedInfo | ERROR_INVALID_FUNCTION | The compat stub's answer: no invite. |

`XUserAreUsersFriends` now answers "nobody is a friend" (it used to say "the room's members").

## Settings and switches removed

`SFXT_XUID`, `SFXT_INSTANCE` as an identity input (the launcher and drop-in still read it for "several games"), `SFXT_NAME`,
`SFXT_SEAT`, `SFXT_BRIDGE_PORT`, `SFXT_LINK_PORT`, `SFXT_LINK_DELAY_MS`. The saved name is read once at start, so a rename
shows at the next launch (there is no `EmberNet_SetName`).

## What is checked, and what is not

`tests/xlive`: the export table and stack cleanup of every callable group, the not-available group by its class letter
(`exports_test.cxx`: the group is exactly the class N rows, each answers its code to a call with no arguments), the sign-in
answers, notifications, overlapped results, the offline services, the save envelope, the DLC loader, the drop-in start and
the import redirect. Not checked without the game: boot to the main menu, creating and loading a save, and what the game
does when the Online menu is entered with these answers.
