.PHONY: help release publish-manifest

RELEASE_INFO ?= build/firmware-release/release-info.json

help:
	@printf '%s\n' \
		'make release           Build and publish a GitHub firmware release.' \
		'make publish-manifest  Update the local manifest from release metadata.'

release:
	@python3 tools/firmware_release_manager.py release

publish-manifest:
	@python3 tools/firmware_release_manager.py publish-manifest \
		"$(RELEASE_INFO)"
