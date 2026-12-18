# plist17.py <in> <out>: convert an iOS 15 CMCapture AVCaptureSession.plist to the 17 device-entry layout.
# 17 identifies each AVCaptureDevices entry by uniqueName ("Back Camera" / "Front Camera" / "Microphone") and no longer has
# uniqueID / modelID / position / localizedName; without uniqueName mediaserverd's sources get no device type
# (FigCaptureSourceStreamsContainer "deviceTypes" assert) and no formats.
import plistlib,sys
# 7 Plus: 15 also lists the telephoto (deviceType 3) and the dual camera (deviceType 4), linked to the wide by 15 uniqueIDs
# (baseCaptureDeviceUniqueID, synchronizedStreamUniqueIDs). 17 links them by name instead (as in the XS's 17.7 D321 plist):
# uniqueName "Back Telephoto Camera" / "Back Dual Camera" with baseCaptureDeviceUniqueName "Back Camera". Naming all three
# "Back Camera" (the first attempt) made mediaserverd abort in csu_preprocessDeviceDicts at launch: white screen, no Setup.
# 15-only link keys are dropped; the XS's visionDataDeliverySupported = false is added to both (it has no vision data on them).
NAMES={3:'Back Telephoto Camera',4:'Back Dual Camera'}
p=plistlib.load(open(sys.argv[1],'rb'))
for d in p['AVCaptureDevices']:
    t=d.get('deviceType')
    if t in NAMES:
        d['uniqueName']=NAMES[t]; d['baseCaptureDeviceUniqueName']='Back Camera'; d.setdefault('visionDataDeliverySupported',False)
        # 15 gives tele/dual no fusion scheme, so 17's still pipeline picks scheme 0 (BWSISNode), which needs a per-sensor
        # noise model the borrowed iPad tuning doesn't have: nil node, mediaserverd aborts ("Can't add a nil node"). Use the
        # wide camera's scheme (GNR, 2 on the 7 Plus), which works with that tuning.
        wide=next((x for x in p['AVCaptureDevices'] if x.get('deviceType') not in NAMES and x.get('position')==1 and x.get('mediaType')=='vide'),{})
        if 'stillImageNoiseReductionAndFusionScheme' in wide: d.setdefault('stillImageNoiseReductionAndFusionScheme',wide['stillImageNoiseReductionAndFusionScheme'])
        for k in ('baseCaptureDeviceUniqueID','synchronizedStreamUniqueIDs','deviceType'): d.pop(k,None)
for d in p['AVCaptureDevices']:
    if 'uniqueName' not in d:
        if d.get('mediaType')=='soun': d['uniqueName']='Microphone'
        elif d.get('localizedName'): d['uniqueName']=d['localizedName']
        elif d.get('position')==1: d['uniqueName']='Back Camera'
        elif d.get('position')==2: d['uniqueName']='Front Camera'
    for k in ('uniqueID','modelID','position','localizedName'): d.pop(k,None)
    # 15's per-format VideoStabilizationTypeOverrideFor{Standard,Cinematic} (2/3) make 17 build a stabilization graph that
    # fails for the back camera (BWGraph "! error", -666: rear video never starts). The iPad 7's 17 plist sets no override and
    # lets 17 choose the type; do the same, keeping VideoStabilizationSupported / CinematicVideoStabilizationSupported.
    for sec in ('FigCaptureStreamFormats','AVCaptureDeviceFormats'):
        for f in d.get('MultiStream',{}).get(sec,{}).values():
            if isinstance(f,dict):
                for k in [k for k in f if k.startswith('VideoStabilizationTypeOverride')]: del f[k]
plistlib.dump(p,open(sys.argv[2],'wb'),fmt=plistlib.FMT_BINARY)
print([d['uniqueName'] for d in p['AVCaptureDevices']])
