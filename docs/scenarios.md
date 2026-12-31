# Reproducible scenarios

Save the full CLI command and seed with every bug report.

## Baseline LAN-like link
```bash
netchaos-cli --packets 10000 --seed 100 --latency-ms 2 --jitter-ms 1
```

## Unstable Wi-Fi
```bash
netchaos-cli --packets 30000 --seed 2026 --latency-ms 35 --jitter-ms 25 --loss 0.015 --duplicate 0.001 --reorder 0.03 --reorder-delay-ms 90
```

## Constrained uplink
```bash
netchaos-cli --packets 20000 --payload-bytes 1200 --seed 777 --latency-ms 80 --jitter-ms 15 --bandwidth-kib 256
```

## Corruption handling
```bash
netchaos-cli --packets 5000 --seed 9191 --corruption 0.01 --trace corruption-run.jsonl
```

These are example inputs, not claims about measured real-world networks.
