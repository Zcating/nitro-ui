# Public Suffix List subset

`public_suffix_list.dat` is the rule list from
[publicsuffix.org](https://publicsuffix.org/list/public_suffix_list.dat)
(snapshot 2026-12-21) with comments removed. It includes both the ICANN and
private domain sections. Licensed under the Mozilla Public License 2.0; see
`LICENSE`. The file is embedded into `libnitroui.so` at build time by
`packages/nitro-ui-runtime/harmony/CMakeLists.txt` and used by
`HttpCookies.cpp` to reject public-suffix cookie domains.
