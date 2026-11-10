# HOOKS: the room host's invite (XLIVE_API §9.1): EmberNet_AcceptRoomInvite keeps an XINVITE_INFO for the room host's
# cached session and posts XN_LIVE_INVITE_ACCEPTED; XInviteGetAcceptedInfo answers it.
target_sources(sfxt_xlive_core PRIVATE "${SFXT_XLIVE_DIR}/core/Invite.cxx")
