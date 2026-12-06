# Gems (docs/design/EMBER_GEMS.md). The game-facing half joins sfxt_game under its rule (Windows and Detours only): the
# player's gem units in the loaded save (GemUnits). The shell side (sfxt_ember) turns a fighter's choice into ids and
# fits the room's pick to the table's gem rule (SfxtSaveGems), and reads the game's own words for each gem
# (SfxtGameText, SfxtGemText), and the picker's Gems page, the gem editor's pages and their drawing (SfxtGemChoice,
# SfxtGemPages, SfxtGemDraw with its pieces and panes, SfxtGemBoards with each page's own side). The gem table, the presets and the seat's codec are the adapter's (SfxtGems, the top-level
# CMakeLists.txt), so the room host checks a seat with no game.
target_sources(sfxt_game PRIVATE "${SFXT_GAME_DIR}/GemUnits.cxx")
target_sources(sfxt_ember PRIVATE "${SFXT_EMBER_DIR}/SfxtSaveGems.cxx" "${SFXT_EMBER_DIR}/SfxtSaveGemsLive.cxx"
	"${SFXT_EMBER_DIR}/SfxtGameText.cxx" "${SFXT_EMBER_DIR}/SfxtGemText.cxx"
	"${SFXT_EMBER_DIR}/SfxtGemChoice.cxx" "${SFXT_EMBER_DIR}/SfxtGemPages.cxx" "${SFXT_EMBER_DIR}/SfxtGemDraw.cxx"
	"${SFXT_EMBER_DIR}/SfxtGemBoards.cxx")
