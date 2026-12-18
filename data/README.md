# Test data

Static fires recorded on the ARROW stand. Each folder holds the raw capture exactly as the
stand wrote it, the script or command that turns it into thrust, and the results.

| Test | Date | Motor | Result | Folder |
|---|---|---|---|---|
| Static fire 2 | 2026-08-22 | 67 mm, two-grain BATES, potassium-nitrate sugar propellant | **J637**: 700 N·s, 1375 N peak, 1.10 s burn | [`static_fire_2/`](static_fire_2) |

Static fire 1 is not included.

## Using the data

- **In a flight simulator:** load `BURST_0005.eng` into OpenRocket or RockSim as a custom
  motor. Check its header (diameter, length, masses) against your motor first.
- **For your own analysis:** the raw `.bin` is the master copy. The frame format is in
  [`docs/data-format.md`](../docs/data-format.md); the folder's README shows how to get a
  CSV of every sample.

## Adding a test

Make a folder per test (`static_fire_3/`, ...) holding:

1. The stand's `BURST_nnnn.bin` and `BURST_nnnn.json`, unmodified. The desktop app saves
   them to `Documents/ARROW/tests/<date>_<time>_BURST_nnnn/` after checking their CRC
   against the stand's.
2. The motor's details: dimensions, loaded and propellant masses, propellant, nozzle.
3. A README with the results, the load-cell scale used, and anything unusual about the
   test (weather, ignition, damage).

CSV files are ignored by git (`*.csv` in `.gitignore`); keep the binary capture and
regenerate CSVs from it.

## License

The test data, plots and reports in this folder are licensed under Creative Commons
Attribution 4.0 International ([`LICENSE`](LICENSE), CC BY 4.0). If you use them, credit
"ARROW Motor Test Stand" and link to this repository. The scripts are under the MIT
licence in the [root `LICENSE`](../LICENSE).
