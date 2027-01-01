"""Turns the pictures of `TiniTests --screenshots <dir>` into the ones of the README and the website.

    python Assets/Screenshots/make_images.py <dir>      (needs Pillow, and Chrome for the banner)
"""
import pathlib, shutil, subprocess, sys, tempfile
from PIL import Image

source = pathlib.Path(sys.argv[1]).resolve()
root = pathlib.Path(__file__).resolve().parents[2]
shots = root / "Assets/Screenshots"

names = ["amp", "rig", "pedal", "two", "search", "picker", "library", "tuner", "presets"]
pictures = {name: Image.open(source / f"{name}.png").convert("RGB") for name in names}

for name, picture in pictures.items():
    if name != "amp":   # only on the website
        picture.save(shots / f"{name}.png", optimize=True)
pictures["amp"].save(root / "site/screenshots/main.png", optimize=True)

# the website's feature pictures: the part of a page that the text is about
crops = {
    "chain": ("rig", (24, 138, 2216, 390)),
    "library": ("library", (50, 114, 1500, 1000)),
    "presets": ("presets", (769, 111, 1472, 1085)),
    "graphs": ("two", (50, 442, 2190, 1262)),
    "pedals": ("picker", (50, 442, 1118, 1000)),
    "tuner": ("tuner", (440, 556, 1800, 1076)),
}
for name, (page, box) in crops.items():
    pictures[page].crop(box).save(root / f"site/screenshots/{name}.webp", quality=90, method=6)

# the tour: every page for a moment, with a short cross-fade
tour = [pictures[n].resize((1120, 700), Image.LANCZOS) for n in ["rig", "pedal", "two", "search", "picker", "library", "tuner", "presets"]]
frames, durations = [], []
for now, after in zip(tour, tour[1:] + tour[:1]):
    frames.append(now)
    durations.append(2000)
    for step in range(1, 4):
        frames.append(Image.blend(now, after, step / 4))
        durations.append(60)
frames[0].save(shots / "tour.webp", save_all=True, append_images=frames[1:], duration=durations, loop=0, quality=88, method=6)

# the banner for links
chrome = next(filter(None, [shutil.which("chrome"), r"C:\Program Files\Google\Chrome\Application\chrome.exe"]))
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as profile:
    subprocess.run([chrome, "--headless=new", "--disable-gpu", "--allow-file-access-from-files", f"--user-data-dir={profile}", "--window-size=1200,630",
                    f"--screenshot={root / 'site/assets/og-banner.png'}", (root / "site/assets/og-banner.src.html").as_uri()], check=True, capture_output=True)
