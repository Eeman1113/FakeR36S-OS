################################################################################
#
# screentime (FakeR36S-OS play time per game, per day and per hour)
#
################################################################################

SCREENTIME_SITE = $(SCREENTIME_PKGDIR)
SCREENTIME_SITE_METHOD = local
SCREENTIME_LICENSE = GPL-2.0
SCREENTIME_DEPENDENCIES = sdl2 imgui

define SCREENTIME_BUILD_CMDS
	$(TARGET_CXX) $(TARGET_CXXFLAGS) -std=c++11 -O2 \
		-I$(STAGING_DIR)/usr/include/SDL2 \
		-o $(@D)/screentime $(@D)/screentime.cpp \
		$(TARGET_LDFLAGS) -lSDL2 -limgui
endef

define SCREENTIME_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/screentime $(TARGET_DIR)/usr/bin/screentime
endef

$(eval $(generic-package))
