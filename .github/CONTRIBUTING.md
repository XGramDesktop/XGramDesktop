# Contributing to XGram Desktop

[Set up a build](../docs/project-overview.md#developing-xgram) · [Open an issue](https://github.com/XGramDesktop/XGramDesktop/issues/new/choose) · [Read the guides](https://xgramdesktop.github.io/XGramDocs/)

## Choose a contribution

- **Bug fixes** — give the XGram version and steps that reproduce the problem.
- **New features** — describe the use case in a feature request before a large change.
- **Documentation** — send user guide updates to [XGramDocs](https://github.com/XGramDesktop/XGramDocs). Keep build instructions in this repository.
- **Translations** — keep the English and Russian wording consistent with the interface.

## Set up your fork

Clone your fork with its submodules. Add the project as an upstream remote once.

```sh
git remote add upstream https://github.com/XGramDesktop/XGramDesktop.git
git fetch upstream main
git switch -c my-change upstream/main
git submodule update --init --recursive
```

For changes based on a specific release, check which branch contains the relevant code and name it in your pull request. Build guides are available for [Windows](../docs/building-win-x64.md), [Linux](../docs/building-linux.md) and [macOS](../docs/building-mac.md).

## Before opening a pull request

1. Keep each pull request focused on one change. Follow the [code review guidelines](../REVIEW.md).
2. Test the affected behavior and describe what you checked. For interface changes include a screenshot with sample data.
3. Review the diff for unrelated files, credentials, local settings, logs and session data. Never commit `tdata`.
4. Squash temporary commits into a clear change. Explain the problem and link the relevant issue in the pull request.

For questions about using XGram, visit [XGram Talk](https://t.me/xgramtalk).
