-include ../../Makefile.include
include SHADERC-VERSION
DEPS = Makefile SHADERC-VERSION ../../download-files.include

THIRD_PARTY = GLSLANG SPIRV_HEADERS SPIRV_TOOLS

# shaderc builds the sources of its third party libraries
CMAKE_OPTIONS= \
	-DSHADERC_SKIP_TESTS=ON \
	-DSHADERC_SKIP_EXAMPLES=ON \
	-DSHADERC_SKIP_COPYRIGHT_CHECK=ON \
	-DSHADERC_ENABLE_WGSL_OUTPUT=OFF \
	-DSHADERC_GLSLANG_DIR=$(CURDIR)/$(PLATFORM)/third_party/glslang \
	-DSHADERC_SPIRV_HEADERS_DIR=$(CURDIR)/$(PLATFORM)/third_party/spirv-headers \
	-DSHADERC_SPIRV_TOOLS_DIR=$(CURDIR)/$(PLATFORM)/third_party/spirv-tools \
	-DSPIRV_SKIP_TESTS=ON \
	-DSPIRV_SKIP_EXECUTABLES=ON \
	-DSPIRV_WERROR=OFF \
	-DENABLE_GLSLANG_BINARIES=OFF \
	-DENABLE_CTEST=OFF

ifeq ($(CROSS_COMPILING), yes)
  DEPS += ../../Makefile.include
else
  ROOT_DIR := $(shell dirname $(realpath $(lastword $(MAKEFILE_LIST))))

  ifeq ($(PLATFORM),)
    PLATFORM = native
    TARBALLS_LOCATION = $(ROOT_DIR)
    BASE_URL ?= https://mirrors.kodi.tv/build-deps/sources
    RETRIEVE_TOOL := curl
    RETRIEVE_TOOL_FLAGS := -LsS --create-dirs --retry 10 --retry-connrefused -o
    ARCHIVE_TOOL := tar
    ARCHIVE_TOOL_FLAGS := --strip-components=1 -xf
    CMAKE := cmake -DCMAKE_INSTALL_PREFIX=$(PREFIX) -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_PREFIX_PATH=$(PREFIX)
    HASH_TOOL := sha512sum
  endif
endif

LIBDYLIB=$(PLATFORM)/build/$(BYPRODUCT)

# the sources of the third party libraries come from the same place as shaderc, and can be
# overridden like FULL_URL is
$(foreach lib,$(THIRD_PARTY),$(eval $(lib)_URL ?= $$(BASE_URL)/$$($(lib)_ARCHIVE)))

include ../../download-files.include

.PHONY: .installed-native download-third-party

# the same retries and hash check as download-files.include, for the third party archives
define NL


endef

define download_third_party
	{\
	  cd $(TARBALLS_LOCATION) ;\
	  if [ -f "$($(1)_ARCHIVE)" ] && [ "$$($(HASH_TOOL) $($(1)_ARCHIVE) | cut -f 1 -d " ")" = "$($(1)_SHA512)" ]; then exit 0; fi ;\
	  ATTEMPTS=1 ;\
	  while [ "$${ATTEMPTS}" -le 3 ]; do \
	    echo "download $($(1)_ARCHIVE) attempt $$ATTEMPTS" ;\
	    $(RETRIEVE_TOOL) $(RETRIEVE_TOOL_FLAGS) $($(1)_ARCHIVE) $($(1)_URL) ;\
	    [ "$$($(HASH_TOOL) $($(1)_ARCHIVE) | cut -f 1 -d " ")" = "$($(1)_SHA512)" ] && exit 0 ;\
	    echo "Error: failed to verify hash sum of $($(1)_ARCHIVE), retrying.." ;\
	    ATTEMPTS=$$((ATTEMPTS + 1)) ;\
	    sleep 3 ;\
	  done ;\
	  exit 1 ;\
	}
endef

download: download-third-party

download-third-party:
	$(foreach lib,$(THIRD_PARTY),$(call download_third_party,$(lib))$(NL))

all: .installed-$(PLATFORM)

.configured-$(PLATFORM): $(DEPS) | $(TARBALLS_LOCATION)/$(ARCHIVE).$(HASH_TYPE) download-third-party
ifeq ($(PREFIX),)
	@echo
	@echo "ERROR: please set PREFIX to the kodi install path e.g. make PREFIX=/usr/local"
	@exit 1
endif
	rm -rf $(PLATFORM); mkdir -p $(PLATFORM)/build
	cd $(PLATFORM); $(ARCHIVE_TOOL) $(ARCHIVE_TOOL_FLAGS) $(TARBALLS_LOCATION)/$(ARCHIVE)
	mkdir -p $(PLATFORM)/third_party/glslang $(PLATFORM)/third_party/spirv-headers $(PLATFORM)/third_party/spirv-tools
	cd $(PLATFORM)/third_party/glslang; $(ARCHIVE_TOOL) $(ARCHIVE_TOOL_FLAGS) $(TARBALLS_LOCATION)/$(GLSLANG_ARCHIVE)
	cd $(PLATFORM)/third_party/spirv-headers; $(ARCHIVE_TOOL) $(ARCHIVE_TOOL_FLAGS) $(TARBALLS_LOCATION)/$(SPIRV_HEADERS_ARCHIVE)
	cd $(PLATFORM)/third_party/spirv-tools; $(ARCHIVE_TOOL) $(ARCHIVE_TOOL_FLAGS) $(TARBALLS_LOCATION)/$(SPIRV_TOOLS_ARCHIVE)
	cd $(PLATFORM)/build; $(CMAKE) $(CMAKE_OPTIONS) ..
	touch $@

$(LIBDYLIB): .configured-$(PLATFORM)
	$(MAKE) -C $(PLATFORM)/build

.installed-$(PLATFORM): .configured-$(PLATFORM)
	$(MAKE) -C $(PLATFORM)/build install
	touch $@

clean:
	$(MAKE) -C $(PLATFORM)/build clean
	rm -f .installed-$(PLATFORM) .configured-$(PLATFORM)

distclean:
	rm -rf $(PLATFORM) .installed-$(PLATFORM) .configured-$(PLATFORM)
