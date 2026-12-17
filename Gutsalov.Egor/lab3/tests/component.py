import os
import re
import subprocess
import sys


EXECUTABLE = sys.argv[1]
CPUS = len(os.sched_getaffinity(0))
RESULT = re.compile(r"RESULT (\w+) writers=(\d+) readers=(\d+) mutex=PASS lock-free=PASS")
TIMING = re.compile(
    r"(\w+)\s+(\d+)\s+(\d+)\s+(all|(?:writer|reader)-\d+)\s+(\d+\.\d+)\s+(\d+\.\d+)"
)


def run(*arguments, code=0):
    command = [EXECUTABLE, *map(str, arguments)]
    result = subprocess.run(command, capture_output=True, text=True, timeout=30)
    if result.returncode != code:
        raise AssertionError(f"{command} exited {result.returncode} (expected {code})\n"
                             f"{result.stdout}{result.stderr}")
    return result


def check_runs(result, expected, items, repeats, limit):
    header, *lines = result.stdout.splitlines()
    assert header == f"items={items} repeats={repeats} max_threads={limit}", result.stdout
    results = [RESULT.fullmatch(line) for line in lines if line.startswith("RESULT ")]
    assert all(results), result.stdout
    actual = [(match[1], int(match[2]), int(match[3])) for match in results]
    assert actual == expected, (actual, expected)

    assert "Mean elapsed time (ms)" in lines, result.stdout
    timing_rows = [TIMING.fullmatch(line) for line in lines]
    actual_workers = [(match[1], int(match[2]), int(match[3]), match[4])
                      for match in timing_rows if match]
    expected_workers = []
    for name, writers, readers in expected:
        workers = ["all", *(f"writer-{i + 1}" for i in range(writers)),
                   *(f"reader-{i + 1}" for i in range(readers))]
        expected_workers.extend((name, writers, readers, worker) for worker in workers)
    assert actual_workers == expected_workers, (actual_workers, expected_workers)


def mixed_pairs(writers, readers, limit):
    return [("mixed", w, r) for w in range(1, writers + 1) for r in range(1, readers + 1)
            if w + r <= limit]


def matrix():
    limit = min(CPUS, 4)
    readers = max(1, limit - 1)
    expected = [("writers", limit, 0), ("readers", 0, readers)]
    expected += mixed_pairs(limit, readers, limit)
    result = run("--max-threads", limit, "--writers", limit, "--readers", readers,
                 "--writes", 129, "--reads", 129, "--repeats", 3)
    check_runs(result, expected, 129, 3, limit)


def edges():
    limit = min(CPUS, 4)
    expected = [("writers", limit, 0), ("readers", 0, limit)]
    expected += mixed_pairs(limit, limit, limit)
    for items in (0, 1):
        result = run("--max-threads", limit, "--writers", limit, "--readers", limit,
                     "--items", items, "--repeats", 2)
        check_runs(result, expected, items, 2, limit)

    result = run("--scenario", "writers", "--max-threads", 1, "--reads", 17)
    check_runs(result, [("writers", 1, 0)], 17, 3, 1)
    result = run("--scenario", "readers", "--max-threads", 1, "--writes", 17)
    check_runs(result, [("readers", 0, 1)], 17, 3, 1)


def stress():
    limit = min(CPUS, 4)
    if limit < 2:
        expected = [("writers", 1, 0), ("readers", 0, 1)]
        scenario = "all"
    else:
        expected = mixed_pairs(limit - 1, limit - 1, limit)
        scenario = "mixed"
    result = run("--scenario", scenario, "--max-threads", limit, "--items", 12003,
                 "--repeats", 4)
    check_runs(result, expected, 12003, 4, limit)


def arguments():
    assert "Usage:" in run("--help").stdout
    for arguments, expected in [
        (("--invalid", "0"), "unknown option"),
        (("--items",), "missing value"),
        (("--items", "-1"), "nonnegative integer"),
        (("--items", "7x"), "nonnegative integer"),
        (("--items", "9" * 50), "nonnegative integer"),
        (("--items", 2**31 + 1), "range of nonnegative int"),
        (("--writers", 0), "must be between"),
        (("--readers", 0), "must be between"),
        (("--max-threads", CPUS + 1), "must be between"),
        (("--max-threads", 1, "--readers", 2), "must be between"),
        (("--max-threads", 1, "--scenario", "mixed"), "requires at least two threads"),
        (("--repeats", 0), "at least 1"),
        (("--writes", 7, "--reads", 8), "must match"),
        (("--scenario", "invalid"), "unknown scenario"),
    ]:
        result = run(*arguments, code=2)
        assert expected in result.stderr, result.stderr


if __name__ == "__main__":
    {"matrix": matrix, "edges": edges, "stress": stress, "arguments": arguments}[sys.argv[2]]()
