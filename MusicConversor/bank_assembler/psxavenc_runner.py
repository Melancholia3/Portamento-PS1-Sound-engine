import subprocess
import shutil
import os
from pathlib import Path

PSXAVENC_TIMEOUT_SECONDS = 30

class BankAssemblyError(Exception):
    """Raised when the bank assembly cannot be completed safely."""
    pass

def encode_sample(cmd, label=None):
    # cmd is prepared by build_psxavenc_command; we execute it here and
    # translate any failure into a BankAssemblyError. agnostic to samples or offsets

    label = label or cmd[-2]  # Fallback to input wav if no explicit label is provided
    try:
        subprocess.run(cmd, check=True, timeout=PSXAVENC_TIMEOUT_SECONDS)
    except FileNotFoundError:
        raise BankAssemblyError(f"Failed to execute psxavenc for {label}")
    except subprocess.TimeoutExpired:
        raise BankAssemblyError(
            f"psxavenc timed out ({PSXAVENC_TIMEOUT_SECONDS}s) while prcessing {label} "
            "Aborting. "
        )
    except subprocess.CalledProcessError as e:
        raise BankAssemblyError(f"psxavenc failed with exit code ({e.returncode}) while encoding {label}")
    
def resolve_psxavenc(configured_path=None):
    if configured_path and os.path.isfile(configured_path):
        return configured_path

    # Check bundled utility: if present (psxavenc for Unix/Mac, .exe for Windows), 
    # we use it directly without relying on system PATH.
    # The executable should be then on utils/ for this t work
    bundled_name = "psxavenc.exe" if os.name == "nt" else "psxavenc"
    bundled_path = Path(__file__).resolve().parent.parent / "utils" / bundled_name
    if bundled_path.is_file():
        if os.name != "nt" and not os.access(bundled_path, os.X_OK):
            print(f"Found {bundled_path}, but it lacks execute permissions "
                  f"Run: chmod +x {bundled_path}")
        else:
            return str(bundled_path)

    found = shutil.which("psxavenc")
    if found:
        return found

    print("Couldn't found psxavenc in PATH.")
    user_path = input("Enter path to psxavenc.exe (Or press Enter to enter manual mode): ").strip()
    if user_path:
        if os.path.isfile(user_path):
            return user_path
        raise BankAssemblyError(f"Path not found: {user_path}")

    print("Manual mode enabled (dry run): commands will be listed, not executed.")
    return None  # None acts as a signal for the pipeline to switch to manual mode