"""
Export test data to CSV and .ENG (RASP) format.
"""
import csv
import numpy as np
from datetime import datetime
from pathlib import Path


def export_csv(save_dir: Path, timestamps_s: np.ndarray, force_n: np.ndarray,
               analysis: dict, motor_name: str) -> Path:
    """
    Export test data to CSV format.

    Args:
        save_dir: directory to save file
        timestamps_s: time array
        force_n: force array
        analysis: analysis results dict
        motor_name: name of motor tested

    Returns:
        Path to saved CSV file
    """
    timestamp_str = datetime.now().strftime("%Y%m%d_%H%M%S")
    filename = f"{motor_name}_{timestamp_str}.csv"
    filepath = save_dir / filename

    with open(filepath, 'w', newline='') as f:
        writer = csv.writer(f)

        # Write metadata
        writer.writerow(['Motor Name', motor_name])
        writer.writerow(['Test Date', datetime.now().isoformat()])
        writer.writerow(['Total Impulse (Ns)', f"{analysis['total_impulse_ns']:.2f}"])
        writer.writerow(['Peak Thrust (N)', f"{analysis['peak_thrust_n']:.2f}"])
        writer.writerow(['Average Thrust (N)', f"{analysis['average_thrust_n']:.2f}"])
        writer.writerow(['Burn Time (s)', f"{analysis['burn_time_s']:.3f}"])
        writer.writerow(['Motor Class', analysis['motor_class']])
        writer.writerow([])

        # Write data
        writer.writerow(['Time (s)', 'Force (N)'])
        for t, f in zip(timestamps_s, force_n):
            writer.writerow([f"{t:.6f}", f"{f:.3f}"])

    return filepath


def export_eng(save_dir: Path, timestamps_s: np.ndarray, force_n: np.ndarray,
               analysis: dict, motor_name: str, diameter_mm: float,
               length_mm: float, propellant_mass_g: float, total_mass_g: float,
               delays: str = 'P', manufacturer: str = 'ARROW',
               step_s: float = 0.010) -> Path:
    """
    Export to .ENG (RASP) format for OpenRocket, RockSim and similar tools.

    The RASP header is seven whitespace-separated fields:
        name diameter_mm length_mm delays propellant_kg total_kg manufacturer
    Masses are taken in grams (as the UI enters them) and written in kg.

    Args:
        save_dir: directory to save file
        timestamps_s: time array
        force_n: force array
        analysis: analysis results dict
        motor_name: motor identifier (whitespace becomes '_': it is one header field)
        diameter_mm: motor diameter
        length_mm: motor length
        propellant_mass_g: propellant mass
        total_mass_g: loaded motor mass (case + propellant); there is no default
            because a guessed case mass skews every simulation that uses the file
        delays: RASP delay list; 'P' (plugged) for a static test motor
        manufacturer: manufacturer field
        step_s: curve resolution (bin width) in seconds

    Returns:
        Path to saved .ENG file
    """
    if total_mass_g < propellant_mass_g:
        raise ValueError(f"total mass {total_mass_g} g is less than the "
                         f"propellant mass {propellant_mass_g} g")
    start_idx, end_idx = analysis['burn_start_idx'], analysis['burn_end_idx']
    if end_idx <= start_idx:
        raise ValueError("no burn detected: nothing to export as a thrust curve")
    points = _eng_curve(timestamps_s, force_n, start_idx, end_idx, step_s)
    name = "_".join(motor_name.split())

    timestamp_str = datetime.now().strftime("%Y%m%d")
    filename = f"{name}_{timestamp_str}.eng"
    filepath = save_dir / filename

    with open(filepath, 'w') as f:
        f.write(f"; {name} static test, exported {datetime.now().date().isoformat()} "
                f"by the ARROW test stand\n")
        f.write(f"; total impulse {analysis['total_impulse_ns']:.1f} N*s, "
                f"peak {analysis['peak_thrust_n']:.0f} N, burn {analysis['burn_time_s']:.3f} s\n")
        f.write(f"; {step_s * 1e3:g} ms bin means over the burn window; t = 0 at burn start\n")
        f.write(f"{name} {diameter_mm:g} {length_mm:g} {delays} "
                f"{propellant_mass_g / 1000:.4f} {total_mass_g / 1000:.4f} {manufacturer}\n")
        for t, thrust in points:
            f.write(f"   {t:.5f} {thrust:.1f}\n")

    return filepath


def _eng_curve(timestamps_s: np.ndarray, force_n: np.ndarray, start_idx: int,
               end_idx: int, step_s: float) -> list[tuple[float, float]]:
    """
    The burn window as RASP points: step_s bin means from t = 0 at start_idx,
    thrust clipped at 0, then (burn time, 0) to close the curve.

    Bins cover [start_idx, end_idx) so the last bin's mean time is always
    before the closing point. Raw samples are binned rather than written
    one by one: a full-rate burn is thousands of points, and single samples
    carry noise and igniter transients a flight simulation should not see.
    """
    t = timestamps_s[start_idx:end_idx + 1] - timestamps_s[start_idx]
    f = force_n[start_idx:end_idx + 1]
    k = np.floor(t[:-1] / step_s).astype(int)
    n = np.bincount(k)
    used = n > 0
    t_mean = np.bincount(k, weights=t[:-1])[used] / n[used]
    f_mean = np.bincount(k, weights=f[:-1])[used] / n[used]
    points = [(float(ti), max(0.0, float(fi))) for ti, fi in zip(t_mean, f_mean)]
    points.append((float(t[-1]), 0.0))
    return points
