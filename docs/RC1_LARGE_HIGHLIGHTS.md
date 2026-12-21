# RUDRA 1.5 RC1 · Controlling broad white highlights

The analytic master accepts an optional `clip_fill_large_max_ev` between 0 and 1.5 stops. The default stays at 1.5. Use 0.5 as a shot-specific trial when a blown-out sky or window develops shading unsupported by the scene. Inspect the result alongside the default. Keep the default where the existing falloff helps model a real light.

This parameter limits the automatic luminance rise from the boundary toward the center of a fully clipped region covering at least 0.5% of the frame. It preserves the existing small-light calculation. An explicit peak override takes priority. Zero removes the automatic rise on large regions while retaining other fill stages. The parameter is recorded in the EXR and sidecar when active and nondefault. It is available through the master request JSON. The desktop UI and learned ACES route are unchanged.

## Example in PowerShell

From the repository root, substitute a source path and a fresh output name. The Python subprocess passes the JSON intact across PowerShell versions.

```powershell
@'
import json
import subprocess
subprocess.run(["build/rc1_app_audit/cli/Release/rudra-native.exe", "master", "analytic",
                "input.png", "--out", "limited.exr", "--params",
                json.dumps({"clip_fill_large_max_ev": 0.5})], check=True)
'@ | .venv/Scripts/python.exe -
```

## Results on paired SDR and HDR frames

The [highlight baseline](RC1_HIGHLIGHT_QUALITY.md) defines the edge measurements. The six original default RGB masters matched the earlier EXR pixels exactly. The 0.5-stop trial changed only frame 42930 of those six. In particular, the small lights in frame 40590 were identical. The additional sample contains every eligible frame from other Meridian shots with a connected white area of at least 0.5% of the frame, 11 frames from six further shots.

| Sample | Automatic limit | Added differences on flat references | Matching reference edges | Mean absolute error in stops |
| --- | ---: | ---: | ---: | ---: |
| Frame 42930 | 1.5 | 10,528 | 62 | 0.07586 |
| Frame 42930 | 0.5 | 980 | 51 | 0.05999 |
| Six original frames | 1.5 | 17,013 | 11,448 | 0.17108 |
| Six original frames | 0.5 | 7,465 | 11,437 | 0.16542 |
| Eleven additional frames | 1.5 | 6,834 | 32,489 | 0.08409 |
| Eleven additional frames | 0.5 | 3,124 | 19,874 | 0.08224 |

Across the additional frames the lower cap reduced added differences by 54.3% and reduced matching edges by 38.8%. Asset 0000521 alone lost 9,340 matching edges. The aggregate error improved modestly, and two AGX frames had higher error. This is why the lower cap is opt-in.

The downstream grain smoothing can spread a change to neighboring pixels. With sky cleanup off to keep classification aligned with the source, toggling grain smoothing on led to 2,374, 3,012 and 18 changes beyond the large white masks on assets 0000173, 0000223 and 0001431. With grain smoothing off, all three counts were zero. These diagnostic toggles do not affect defaults. These stills do not establish temporal performance.

## Repeat the comparison

Use the baseline's local pairs.json and six default EXRs, the Step 10 corpus and the rebuilt CLI. The script renders temporary EXRs, checks the six default masters, and writes large-cap.json beside the baseline results.

```powershell
.venv/Scripts/python.exe tools/audit_1_5/large_highlights.py build/rc1_app_audit/cli/Release/rudra-native.exe reports/rc1_app_audit/pq-highlights
```
