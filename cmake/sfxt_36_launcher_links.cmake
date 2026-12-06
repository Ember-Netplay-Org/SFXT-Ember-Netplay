# The launcher takes the browser's links (src/sfxt/LauncherLinks, docs/design/PUBLIC_ROOMS.md "The room link"): its game
# window is brought forward after a link reaches the running game. The library's launcher-link parts (platform/LaunchLink,
# platform/LinkScheme) come with ember_neutral, which the launcher window already links.
target_sources(SfxtLauncher PRIVATE "${SFXT_SRC}/LauncherLinks.cxx")
