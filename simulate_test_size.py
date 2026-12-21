"""How often does the forecast test raise a false alarm?  (the test's "size")

The forecast test asks whether the selected model's squared error is lower than the naive guess's, by
averaging the day-by-day difference. Squared errors cluster (calm spells, wild spells), so neighbouring
days are not independent and the ordinary standard error is too small. This script simulates a case where
the true average difference is exactly zero and counts how often each version of the test wrongly says
"significant". A correct 5% test should be wrong 5% of the time.

  python simulate_test_size.py
"""
import numpy as np

rng = np.random.default_rng(2)


def long_run_variance(x, lag):  # Newey-West with Bartlett weights (same formula as stats.h)
    n, m = len(x), x.mean()
    gamma = lambda k: ((x[k:] - m) * (x[:n - k] - m)).sum() / n
    v = gamma(0) + sum(2 * (1 - k / (lag + 1)) * gamma(k) for k in range(1, lag + 1))
    return v if v > 0 else gamma(0)


N, reps = 320, 3000
print(f"False-alarm rate of a two-sided 5% test when the true mean difference is zero (N={N}, {reps} simulations)")
print(f"{'volatility persistence':>24} {'plain':>8} {'NW lag 5':>9} {'NW lag 10':>10} {'NW lag 20':>10}")
for phi, sd in ((0.0, 0.3), (0.5, 0.3), (0.8, 0.3), (0.95, 0.15), (0.95, 0.3)):
    stationary_var = sd ** 2 / (1 - phi ** 2)
    wrong = np.zeros(4)
    for _ in range(reps):
        h = np.empty(N)
        h[0] = rng.standard_normal() * np.sqrt(stationary_var)
        for t in range(1, N):
            h[t] = phi * h[t - 1] + sd * rng.standard_normal()
        d = (np.exp(h - stationary_var / 2) - 1) + rng.standard_normal(N)  # long-run mean zero, persistent level
        mean = d.mean()
        wrong[0] += abs(mean / np.sqrt(d.var(ddof=1) / N)) > 1.96
        for j, lag in enumerate((5, 10, 20)):
            wrong[j + 1] += abs(mean / np.sqrt(long_run_variance(d, lag) / N)) > 1.96
    print(f"{'phi=' + str(phi) + ', sd=' + str(sd):>24} " + " ".join(f"{100 * w / reps:8.1f}%" for w in wrong))
print("\nThe engine uses lag 10 for 320 days. More persistence means more false alarms even after the correction.")
