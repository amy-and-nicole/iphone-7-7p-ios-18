#!/usr/bin/env python3
"""haptics_fullstrength.py <hapticengineconfig.plist>: add the 17 "DefaultWithFullStrength" haptic locality to an
iOS 15 config, in place.

iOS 17's AVHapticServer (audiomxd) rejects a haptic locality the config doesn't define. Ringtone previews and
ringtones play their haptic track with AVPlayerItemHapticPlaybackLocalityDefaultWithFullStrength, so with the
iOS 15 D101/D111 config the player item fails ("Failed to find Locality: DefaultWithFullStrength") and no tone
plays. The iPhone SE 2 (D79) 17 config builds that locality from its own layers; the same rule is applied here
to this model's tuning:
  - "DefaultWithFullStrength Sine Lookup"    = "FullGamut Sine Lookup"    renamed, LayerTypeID 93
  - "DefaultWithFullStrength Sine Transient" = "FullGamut Sine Transient" renamed, LayerTypeID 94
  - "DefaultWithFullStrength Taps"           = "Default Taps" without LocalityGain (layer and zones), LayerTypeID 104
Idempotent: does nothing if the locality is already present.
"""
import copy, plistlib, sys

path = sys.argv[1]
with open(path, 'rb') as f:
    cfg = plistlib.load(f)
layers = cfg['Events'][0]['Layers']
if any(l.get('Locality') == 'DefaultWithFullStrength' for l in layers):
    print('DefaultWithFullStrength already present'); sys.exit(0)
by_name = {l.get('Name'): l for l in layers}

def derive(src, name, type_id, drop_locality_gain=False):
    l = copy.deepcopy(by_name[src])
    l['Name'], l['Locality'], l['LayerTypeID'] = name, 'DefaultWithFullStrength', type_id
    if drop_locality_gain:
        l.pop('LocalityGain', None)
        for z in l.get('Zones', []): z.pop('LocalityGain', None)
    return l

layers += [derive('FullGamut Sine Lookup', 'DefaultWithFullStrength Sine Lookup', 93),
           derive('FullGamut Sine Transient', 'DefaultWithFullStrength Sine Transient', 94),
           derive('Default Taps', 'DefaultWithFullStrength Taps', 104, drop_locality_gain=True)]
with open(path, 'wb') as f:
    plistlib.dump(cfg, f, fmt=plistlib.FMT_BINARY)
print('added DefaultWithFullStrength (3 layers)')
