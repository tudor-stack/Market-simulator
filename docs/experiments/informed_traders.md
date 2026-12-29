# Informed traders and the spread

Issue #102. Results are statements about this model with these parameters, not about real markets.

## Question

**Hypothesis.** More informed traders make the effective spread wider and market makers' P&L lower, because market makers lose on each trade with someone who knows V better.

**Answer.** Neither part holds as stated.

- The effective spread falls from 4.56 to 2.30 bps with the first 10 informed traders, then rises to 3.28 bps with 40. It widens from the start only if informed traders never leave orders in the book.
- P&L per market maker is 6 times higher with 40 informed traders than with none, in all 10 seeds. They earn less per lot, but trade 8 times as much.

![Effective spread, adverse selection and market makers' P&L](informed_traders.svg)

## Setup

| | |
|---|---|
| Market | the default scenario |
| Varied | number of informed traders: 0, 10, 20, 30, 40 (the default is 10) |
| Runs | 10 seeds per value (1001 to 1010), the same for every value; 5 min each, after 10 s of burn-in |
| Intervals | 95%, Student t. Differences are paired by seed |

## Results

| Informed traders | 0 | 10 | 20 | 30 | 40 |
|---|---|---|---|---|---|
| Quoted spread, ticks | 4.55 ± 0.03 | 2.32 ± 0.03 | 3.01 ± 0.02 | 3.34 ± 0.03 | 3.50 ± 0.02 |
| Effective spread, bps | 4.56 ± 0.03 | 2.30 ± 0.03 | 2.88 ± 0.03 | 3.16 ± 0.04 | 3.28 ± 0.04 |
| Realized spread, bps | 4.54 ± 0.03 | 0.61 ± 0.26 | 1.71 ± 0.21 | 2.22 ± 0.18 | 2.43 ± 0.15 |
| Adverse selection, bps | 0.02 ± 0.00 | 1.69 ± 0.27 | 1.17 ± 0.19 | 0.94 ± 0.14 | 0.85 ± 0.12 |
| Distance of the price from V, ticks | 60.0 ± 23.4 | 2.8 ± 0.5 | 2.6 ± 0.5 | 2.6 ± 0.5 | 2.6 ± 0.5 |
| P&L per market maker, thousands | 227 ± 8 | 238 ± 56 | 596 ± 61 | 993 ± 68 | 1,425 ± 77 |
| Market makers' volume, thousand lots | 494 ± 19 | 569 ± 126 | 1,547 ± 156 | 2,762 ± 166 | 4,167 ± 197 |
| Market makers' 1 s markout, ticks | 2.11 ± 0.02 | 1.92 ± 0.10 | 1.73 ± 0.03 | 1.61 ± 0.03 | 1.51 ± 0.02 |
| Informed traders' 1 s markout, ticks | - | 0.76 ± 0.19 | -0.05 ± 0.13 | -0.38 ± 0.10 | -0.52 ± 0.07 |

P&L is in ticks times lots and includes fees. Markout is how far the mid moves in a trader's favour in the second after their fill.

From 10 to 40 informed traders, the paired difference is +0.98 ± 0.05 bps for the effective spread and +1,187 ± 30 thousand for P&L per market maker.

## Why

Two controls, each with one parameter of the informed traders changed. They were added after seeing the results above, to test an explanation for each surprise.

![The same experiment with traders that only take, and with nearly exact signals](informed_traders_controls.svg)

**Why does the spread fall at first?** Informed traders cross the spread with half of their orders. The other half rests one tick inside it, which narrows it. In the first control they only cross (`aggression` 1 instead of 0.5):

| Only take | 0 | 10 | 20 | 30 | 40 |
|---|---|---|---|---|---|
| Effective spread, bps | 4.56 ± 0.03 | 5.38 ± 0.09 | 5.55 ± 0.10 | 5.72 ± 0.11 | 5.86 ± 0.09 |
| P&L per market maker, thousands | 227 ± 8 | 1,370 ± 107 | 1,675 ± 105 | 1,937 ± 90 | 2,148 ± 72 |
| Informed traders' 1 s markout, ticks | - | 0.10 ± 0.34 | -0.59 ± 0.24 | -1.00 ± 0.23 | -1.28 ± 0.21 |

Now the effective spread widens at every step, as the hypothesis says. So the fall comes from the orders they leave in the book.

**Why do market makers earn more?** Each informed trader has its own error about V, with a standard deviation of 2.5 ticks. With more of them, it is more likely that someone is wrong enough to trade when there is no real edge. Their 1 s markout turns negative: the price moves against them, and the other side of the trade gains. In the second control the error is 0.3 ticks:

| Nearly exact signals | 0 | 10 | 20 | 30 | 40 |
|---|---|---|---|---|---|
| Effective spread, bps | 4.56 ± 0.03 | 2.77 ± 0.08 | 2.80 ± 0.08 | 2.82 ± 0.11 | 2.82 ± 0.10 |
| P&L per market maker, thousands | 227 ± 8 | 245 ± 54 | 263 ± 57 | 283 ± 62 | 290 ± 62 |
| Informed traders' 1 s markout, ticks | - | 2.75 ± 0.37 | 2.62 ± 0.36 | 2.60 ± 0.38 | 2.55 ± 0.35 |

Now informed traders are right (markout above 2.5 ticks) and market makers' P&L grows by about 60 thousand instead of 1.2 million. So most of the gain comes from the errors. The spread no longer widens from 10 to 40 traders either (+0.05 ± 0.07 bps), so that part of the first chart comes from the errors too.

Adverse selection is there all the same: it goes from 0.02 to 1.69 bps with the first 10 informed traders. It shows up as less profit per lot, not as a loss.

## Limits

- Market makers don't widen their quotes when they lose to informed traders. They quote a fixed half spread and only skew it by inventory. In a model where they learn from their losses, the spread could react differently.
- The market passes the realism checks with 10 informed traders and default parameters. The other settings were not checked. With 0 informed traders nothing ties the price to V, so that column is a reference, not a realistic market.
- The number of informed traders also changes the total volume and how closely the price follows V. The experiment doesn't hold them fixed.
- P&L of the informed and noise traders depends mostly on where V happens to end, because their positions have no limit. Its intervals are too wide to conclude anything, so it is left out here. It is in the CSV files.
- The book is the simple price-time book used until the matching engine is ready (#50, #86).

## Repeat it

Build the server, start it, then:

```bash
python scripts/experiment.py run configs/experiments/informed_traders.json results.csv --vary "populations[2].count" --values 0 10 20 30 40 --seeds 10
python scripts/experiment.py report results.csv
```

The 50 runs took about 25 minutes with two servers on two cores. Servers on different ports share the work with `--url`; one server is enough, but takes about twice as long. The same seeds give exactly the same numbers.

| Data | Config |
|---|---|
| [`informed_traders.csv`](informed_traders.csv) | [`informed_traders.json`](../../configs/experiments/informed_traders.json) |
| [`informed_traders_taking.csv`](informed_traders_taking.csv) | [`informed_traders_taking.json`](../../configs/experiments/informed_traders_taking.json) |
| [`informed_traders_precise.csv`](informed_traders_precise.csv) | [`informed_traders_precise.json`](../../configs/experiments/informed_traders_precise.json) |
