# Contributing to Litch-Max

We welcome pull requests for Classic and Duck rules, search, evaluation, examples and documentation. The board firmware and companion app pin this library as a Git submodule. Changes to those callers belong in the [Litch repository](https://github.com/foxieproducts/litch).

## Open a pull request

Fork Litch-Max on GitHub and clone your fork. Replace `YOUR-USERNAME` with your GitHub username. [Fork Litch-Max](https://github.com/foxieproducts/litch-max/fork)

```sh
git clone https://github.com/YOUR-USERNAME/litch-max.git
cd litch-max
git switch -c my-change
```

From the repository root, run the CMake build and CTest commands in the README. The **Engine tests** pull request check runs the same suite on Linux with Python 3 and thread support. The network weights and reference positions are included in the checkout. [Build and test the engine](README.md#build)

Commit your changes, push with `git push -u origin my-change`, and open a pull request into `foxieproducts/litch-max:main`. Describe what changed and which tests you ran. For a rules or search bug, include the position (FEN), variant and move that demonstrate the problem. If a board or app change depends on the engine change, link the two pull requests. GitHub may ask a maintainer to approve the workflow run for a first-time contributor.

## Licenses and reporting

Original library code uses MPL 2.0 and original documentation uses CC BY-SA 4.0. For changes to third-party code, weights or generated data, credit the authors, identify the upstream source and retain its license notices. [Software license](LICENSE) · [Documentation license](LICENSE-DOCUMENTATION) · [Third-party notices](THIRD_PARTY_NOTICES.md) · [Engine credits](README.md#engine-credits)

Report suspected vulnerabilities or conduct concerns privately to the Foxie Products maintainers. [Security policy](https://github.com/foxieproducts/litch/blob/main/SECURITY.md) · [Code of conduct](https://github.com/foxieproducts/litch/blob/main/CODE_OF_CONDUCT.md)
