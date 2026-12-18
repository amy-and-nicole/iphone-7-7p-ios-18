# setup17.py <iPad 7 J171 CameraSetup.plist> <out> [<the model's iOS 15 CameraSetup.plist>]: give the phone's camera sensors
# tuning entries in CameraSetup.plist, borrowed from the iPad 7's own sensors (0x0229 back, 0x9762 front, same H9 ISP
# generation). Without an entry, multi-frame noise reduction (GNR, still capture type 5) has no noise model
# ("paramsDataNoiseModel" assert), never delivers the photo, and the Camera app hangs after a rear shot.
# Sensor IDs: from the iOS 15 file's DefaultSensorIDs (what AppleH9CamIn detects; iPhone 7: back 0x0303, front 0x0314; the
# 7 Plus adds PortTypeBackTelephoto), else the iPhone 7's. Back and tele get the iPad's back tuning (the iPad has no tele), front the
# iPad's front tuning.
# Focus-scan/infinity keys are left out: they describe the iPad's focus actuator, not the phone's. FocalLengthCharacterization
# stays: once a sensor has an entry, FigMotionGetGravityFactor requires it ("value" assert at FigMotionProcessingUtilities.c:286,
# -12783, the back camera stream then fails to start). For the tele it comes from the iOS 15 file when that has it (real
# lens/module IDs and a ~56 mm lens instead of the iPad's); back and front keep the iPad's (that's what was tested on the
# iPhone 7, whose output this script must keep byte-identical).
import plistlib,sys,copy
FOCUS={'FocusScanPeakPrediction','FocusScanPositions','MatrixFocus','PeakTrackingVideoFocusSpeed',
       'StillInfinityPosition','VideoInfinityPosition','UseFocusNow'}
SRC={'PortTypeBack':'0x0229','PortTypeFront':'0x9762','PortTypeBackTelephoto':'0x0229'}
p=plistlib.load(open(sys.argv[1],'rb')); t=p['TuningParameters']
ids={'PortTypeBack':'0x0303','PortTypeFront':'0x0314'}
t15={}
if len(sys.argv) > 3:
    t15=plistlib.load(open(sys.argv[3],'rb'))['TuningParameters']
    ids=dict(t15['DefaultSensorIDs'])
order=[k for k in ('PortTypeBack','PortTypeFront') if k in ids]+sorted(k for k in ids if k not in ('PortTypeBack','PortTypeFront'))
for port in order:
    dst=ids[port]; src=SRC.get(port)
    if not src: print(port,dst,'skipped (no iPad tuning to borrow)'); continue
    e={k:copy.deepcopy(v) for k,v in t['PortTypeBack' if port=='PortTypeBackTelephoto' else port][src].items() if k not in FOCUS}
    # The iPhone 7 back camera has OIS, so its multi-frame stills use GNR's OIS method (2); the iPad 7 (no OIS) only has SIS
    # (1) parameters. GNR keys noise models by method, so without OISParameters it finds no noise model and the photo never
    # comes out. Reuse the SIS values for OIS.
    for sec in e.get('GNRParameters',{}).values():
        if isinstance(sec,dict) and 'SISParameters' in sec and 'OISParameters' not in sec:
            sec['OISParameters']=copy.deepcopy(sec['SISParameters'])
    flc=t15.get(port,{}).get(dst,{}).get('FocalLengthCharacterization')
    if port=='PortTypeBackTelephoto' and flc: e['FocalLengthCharacterization']=copy.deepcopy(flc)
    t.setdefault(port,{})[dst]=e
    t['DefaultSensorIDs'][port]=dst
    print(port,dst,'from',src,len(e),'keys'+(' (+ iOS 15 FocalLengthCharacterization)' if port=='PortTypeBackTelephoto' and flc else ''))
plistlib.dump(p,open(sys.argv[2],'wb'),fmt=plistlib.FMT_BINARY)
