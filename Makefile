.PHONY: help release publish-manifest

RELEASE_INFO ?= build/firmware-release/release-info.json

help:
	@printf '%s\n' \
		'make release           Build, release, and enable the OTA manifest.' \
		'make publish-manifest  Manual recovery: update the manifest from release metadata.'

release:
	@python3 tools/firmware_release_manager.py release

publish-manifest:
	@python3 tools/firmware_release_manager.py publish-manifest \
		"$(RELEASE_INFO)"
