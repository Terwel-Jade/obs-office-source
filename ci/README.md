# GitHub Actions (macOS + Windows builds)

These are the official obs-plugintemplate workflows (Linux job removed).
They are stored as `ci/github` because the remote file tools cannot write a
`.github` folder. Before pushing to GitHub, rename `ci/github` to `.github`
at the project root:

```powershell
Move-Item ci\github .github
```

Pushing then builds Windows and macOS packages, which is the easiest way to
get a macOS build from a Windows machine.
