# Notices

Own program, MIT licensed, copyright 2026 km (see `tools/dspvoice/LICENSE`). This directory holds the source of
Formant 1.0.0 as released in `web/engines/formant.dse`. No official firmware, no third-party source code and no
assembler binary is included. The 384 shim words at the start of the body are not built from this source set; see
`README.md`.

## Code

| Part | Origin |
|---|---|
| `engine.asm` | own code, after the formant prototype design of this project (own work). The queue, lifecycle and command handlers follow `tools/dspvoice300fm/engine.asm` (this repository) |
| LFO routines in `engine.asm` (`lfo_block` .. `lfo_set_depth_q`) | copied from this project's own LFO prototype; the seed label is renamed, `lfo_exp` and `lfo_set_depth` (as `lfo_set_depth_q`) take the value already shifted left 16, and `lfo_set_fade` is replaced by `fade_q` |
| `assembler.py`, `build.py` | own code, after `tools/dspvoice300fm/` (this repository) |
| Envelope rate law in `tables.py` | the formant prototype's own table |

The line assembler and the licences of its upstream dependencies: `tools/dspvoice/toolchain` (UPSTREAM.md,
NOTICES.md).

## Published data and formulas

| Item | Source | Licence or status | What is used, and how |
|---|---|---|---|
| Vowel formant frequencies F1..F4 and F0, men, women and children, five vowels | Hillenbrand, J., Getty, L. A., Clark, M. J. and Wheeler, K. (1995). Acoustic characteristics of American English vowels. J. Acoust. Soc. Am. 97(5), 3099-3111. doi:10.1121/1.411872. File `vowdata.ds` in `h95-alldata.zip` | published research data. Obtained from the mirror github.com/santiagobarreda/hillenbrand_et_al_1995, whose README states "Hosted with permission from Jim Hillenbrand"; the mirror repository carries an MIT licence (copyright 2024 Santiago Barreda). zip SHA-256 2560548591e3a726c88549b6dc9d226995616c26874d601c69fee8b9eee9d730, vowdata.ds SHA-256 8d9c75980d2b0c1cd64b928c9c13de519eafffc66d8c1ac64a9b0fc01af20d14 | 75 group means (measurement facts) copied into `tables.H95`, with the SHA-256 of the file they were checked against. No recordings or other files are copied |
| Formant bandwidth above 500 Hz, B = 50 (1 + F^2 / 6e6) | Tappert, C. C., Martony, J. and Fant, G. (1963), as stated in the soundgen R package, function `getBandwidth` in `R/formants_utilities.R` (https://github.com/cran/soundgen, branch master, package version 3.0.0 in DESCRIPTION; SHA-256 of `R/formants_utilities.R` at that version 5f96b09c04cf42ffbbe6e49d2c93b37d39f80144958fbb66667a0928aa9c0fe8) | published formula. soundgen is GPL; only the formula is used, written again in Python, no code copied | `tables.bandwidth`, then the stage damping q = B / F |
| Formant bandwidth below 500 Hz, B = 52.08333 (1 + (F - 500)^2 / 1e5) | Khodai-Joopari, M. and Clermont, F. (2002). "Comparison of formulae for estimating formant bandwidths", as cited and stated in soundgen (same file; the venue is not checked here) | published formula, as above | as above |
| Glottal flow pulse | Rosenberg, A. E. (1971). Effect of glottal pulse shape on the quality of natural vowels. J. Acoust. Soc. Am. 49, 583-590 | published model | trigonometric pulse, opening 40 %, closing 16 %, differentiated and band-limited in `tables.py` |
| State-variable filter | Chamberlin, H. (1980). Musical Applications of Microprocessors | published structure | the four-stage cascade and its exact transfer function in `tables.py` |

Derived values (coefficients, normalization, buzz wave, scales) are computed in `tables.py`.
