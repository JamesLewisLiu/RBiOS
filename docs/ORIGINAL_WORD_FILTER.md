# Word filter startup, normalization and matching

`reflecbeat.dll:1016A422` calls `10169980` after [system sound](ORIGINAL_SYSTEM_SOUND.md). The caller does not branch on AL before emitting `[09]Boot/Taboo`. The next call is [font initialization](ORIGINAL_FONTS.md) at `100769B0`. The native report keeps the loader result separate from this milestone. It contains counts and status, never names or word data.

## Original layout and order

| Address | Native effect |
| --- | --- |
| `101884C0` -> `10058ED0` | Initialize the six rule lists and the additional removal list. The source uses 24-byte vectors at `124A3E40`, 28-byte strings and a seventh vector at +144. The native game owner keeps ordered byte strings, not emulated pointers. |
| `10169980` | Open `/data/others/taboo` through the active AVS registry, seek to end then start, read exactly the file length and close before parsing. A failed open or short read does not create a successful filter. |
| `100589F0`, `10057DF0`, `10057E20` | Check the TAB signature and big-endian CRC-32 over bytes from offset 8 to EOF. Use LF and comma tokenization with empty fields skipped. Do not trim whitespace or translate bytes. |
| `10058C68`..`10058CDB` | Require six count fields. The original discards the results of the six numeric conversions. Only now clear the six rule lists. |
| `10058D09`..`10058DF6` | From each of the next six lines append the second field in each nonempty pair. Preserve duplicates and order. An incomplete pair returns false with the entries already added still present. |
| `10169A20` -> `10058740` | On success append the 29 two-byte strings referenced by the verified PE at `103737F8`..`1037386C` (end exclusive). A second successful call appends again; it does not clear the seventh list. |

The supplied 8,030-byte file declares counts 163, 7, 275, 401, 8 and 6. The actual list sizes are **164, 6, 275, 401, 8 and 6**. Treating those first two declared counts as bounds changes the words used at runtime. No word list, module string or submitted name is stored in the repository.

## Predicate

The two original consumers at `10065A90` and `10143120` call `100587E0`. `10058200` repeatedly removes each entry of list seven in order. Then `10179070` applies the six 84-byte conversion records built at `10058330`. `10178D10` determines whether the cursor advances one or two CP932 bytes. Convert full-width digits and both full-width Latin cases to ASCII digits and lowercase letters, fold ASCII uppercase, then apply two separate katakana-to-hiragana ranges on either side of the trail-byte gap. A second byte that happens to look like ASCII must not be folded independently.

`10057ED0` checks exact matches against lists 0 and 2, substrings against lists 1 and 3, prefixes against list 4 and suffixes against list 5. The search operations are bytewise (`100229F0`, `1001F9F0`), not locale-dependent Unicode comparisons. Only the candidate is normalized. `OriginalGameMain::matchesFilteredName` requires a successfully loaded owner. No name-entry scene or network submission is invoked here.

## Evidence and limits

`rboriginalwordfilter` checks generated data, missing files, partial mutation, repeat loads, all comparison modes, CP932 boundaries, cancellation and mount lifetime. The Apple fixture uses a generated table and runs the same C++ implementation. The original-instruction check is:

```text
python -B tools/verify_original_word_filter.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rboriginalwordfilter> --report <fresh-json>
```

The check runs the four-byte-pointer program in isolated test memory with CRT allocation, string tokenization and AVS I/O boundaries supplied by the host. The original CRC, parsing, vector changes, code-page transformations and predicates run as instructions. Compare all seven ordered lists, normalized bytes by digest, and the Boolean result. Ten loads include repeats and malformed inputs. The 3,954 comparisons include each of 860 entries alone and with three surrounding-text arrangements; 2,139 matched and 1,815 did not. The test only exchanges candidates in a local process pipe. Native safety guards reject oversized files above 16 MiB, invalid module pointers and unsafe string extents rather than reproducing invalid native accesses. Full game input, on-screen text and interactive name entry still require integration.
