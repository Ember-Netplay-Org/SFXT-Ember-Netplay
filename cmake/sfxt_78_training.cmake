# Training (docs/design/EMBER_TRAINING.md): the game's own Training mode entered and left with no game menu, from Ember's
# Home and from a room's Wait in Training. The game-facing half joins sfxt_game under its rule (Windows and Detours only):
# the Training launch and the battle's follow (TrainingMode), the battle's pads for the lab (TrainingPads), the fighters as
# the frame meter reads them (FighterReader). The library glue: the runtime's Training service with the room's call
# (SfxtTraining), Training's layer of the overlay (SfxtTrainingLayer: its input and what it draws), and one Training
# battle as Ember follows it (SfxtTrainingBattle: the frame meter fed by SfxtMeterSample, the hitboxes of SfxtHitboxes,
# Ember's lab's hold on the battle, SfxtTrainingLab), with the lab's controls and HUD on the overlay's side
# (SfxtTrainingHost).
target_sources(sfxt_game PRIVATE "${SFXT_GAME_DIR}/TrainingMode.cxx" "${SFXT_GAME_DIR}/TrainingPads.cxx" "${SFXT_GAME_DIR}/FighterReader.cxx")
target_sources(sfxt_ember PRIVATE "${SFXT_EMBER_DIR}/SfxtTraining.cxx" "${SFXT_EMBER_DIR}/SfxtTrainingLayer.cxx"
    "${SFXT_EMBER_DIR}/SfxtTrainingBattle.cxx" "${SFXT_EMBER_DIR}/SfxtMeterSample.cxx" "${SFXT_EMBER_DIR}/SfxtTrainingLab.cxx"
    "${SFXT_EMBER_DIR}/SfxtTrainingHost.cxx" "${SFXT_EMBER_DIR}/SfxtHitboxes.cxx")
# Its developer switches (DevTraining: SFXT_DEV_TRAINING, SFXT_DEV_LAB, ...) come with the dev room, in a lab build only
# (cmake/sfxt_80_lab_sidecar.cmake).
