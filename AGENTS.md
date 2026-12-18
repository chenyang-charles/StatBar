# StatBar maintainer workflow

For maintainer work on `chenyang-charles/StatBar`, sync each completed change set to GitHub and publish a new GitHub Release, including for documentation-only changes. Group related edits from one request into one release. Follow any explicit instructions for a different scope or version.

1. Review the diff. Include only work intended for this project. Keep personal settings, local paths, credentials and generated binaries out of Git.
2. Use the requested version or increment the patch version by default. Update `VERSION`, the numeric and string versions in `src/app.rc`, and the bilingual release notes in `docs/releases/vX.Y.Z.md`.
3. Build with `build.cmd` and run `build.cmd test`. For changes to window behavior, build `build.cmd visibility` and run the relevant desktop tests against the new executable.
4. Push the tested changes to the upstream `main` branch. The version change triggers the Windows workflow. Check that the build, tests and release succeed.
5. Verify the release tag points to the tested commit. Download the public EXE, ZIP and SHA256SUMS.txt, check both hashes, and compare the executable inside the ZIP with the standalone download. Report the release link and any incomplete steps.

Keep already published tags and releases intact. This workflow applies to maintainer releases. Contributors can submit pull requests without publishing.
