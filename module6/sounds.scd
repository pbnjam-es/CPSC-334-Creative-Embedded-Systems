// sounds.scd: instruments for transit_music.py (same voices as the browser sim).
// Run on the Pi:  QT_QPA_PLATFORM=offscreen pw-jack sclang sounds.scd
// Python plays them by sending OSC straight to scsynth (port 57110):
//   new notes go into group 100, the drone pad is node 2000, the effects synth is node 3000.

s.options.numOutputBusChannels = 2;
s.options.numInputBusChannels = 0;
s.options.memSize = 8192 * 4;

s.waitForBoot {
    ~fx = Bus.audio(s, 2);

    // Whalley: a real plucked string (Karplus-Strong)
    SynthDef(\pluck, { |freq = 440, amp = 0.5, pan = 0|
        var env = EnvGen.kr(Env([1, 1, 0], [1.2, 0.3]), doneAction: 2);
        var sig = Pluck.ar(WhiteNoise.ar(0.6), Impulse.kr(0), 0.05, freq.reciprocal, 2.0, 0.35);
        sig = LPF.ar(sig, 4500);
        Out.ar(~fx, Pan2.ar(sig * env * amp * 0.7, pan));
    }).add;

    // Grand Ave's voice. The filter follows the note's pitch, so high notes aren't muffled.
    SynthDef(\square, { |freq = 440, amp = 0.5, pan = 0|
        var env = EnvGen.kr(Env([0, 1, 0.001], [0.01, 0.6], [\lin, \exp]), doneAction: 2);
        var sig = LPF.ar(Pulse.ar(freq, 0.5), XLine.kr((freq * 6).max(2600), (freq * 2).max(500), 0.4));
        Out.ar(~fx, Pan2.ar(sig * env * amp * 0.2, pan));
    }).add;

    SynthDef(\bell, { |freq = 440, amp = 0.5, pan = 0|
        var env = EnvGen.kr(Env([0, 1, 0.001], [0.004, 1.6], [\lin, \exp]), doneAction: 2);
        var sig = SinOsc.ar(freq * [1, 2.76, 5.4], 0, [1, 0.35, 0.12]).sum;
        Out.ar(~fx, Pan2.ar(sig * env * amp * 0.24, pan));
    }).add;

    SynthDef(\marimba, { |freq = 440, amp = 0.5, pan = 0|
        var env = EnvGen.kr(Env([0, 1, 0.001], [0.003, 0.5], [\lin, \exp]), doneAction: 2);
        var sig = SinOsc.ar(freq * [1, 4], 0, [1, 0.25]).sum;
        Out.ar(~fx, Pan2.ar(sig * env * amp * 0.34, pan));
    }).add;

    // minor-stop percussion tick
    SynthDef(\hat, { |hpf = 6500, dur = 0.05, amp = 0.05|
        var env = EnvGen.kr(Env([1, 0.001], [dur], \exp), doneAction: 2);
        Out.ar(~fx, (HPF.ar(WhiteNoise.ar, hpf) * env * amp) ! 2);
    }).add;

    // whoosh before a train changes the key
    SynthDef(\riser, { |amp = 0.2|
        var env = EnvGen.kr(Env([0, 1, 0], [0.5, 0.08]), doneAction: 2);
        var sig = BPF.ar(WhiteNoise.ar, XLine.kr(250, 5000, 0.55), 0.25);
        Out.ar(~fx, (sig * env * amp * 2) ! 2);
    }).add;

    // the city drone: three saws on the current key's chord, brightens on each train
    SynthDef(\pad, { |f0 = 65.41, f1 = 164.81, f2 = 196.0, amp = 0, t_bump = 0|
        var freqs = Lag.kr([f0, f1, f2], 0.08);
        var bump = EnvGen.kr(Env([0, 1, 0], [0, 1.8], -4), t_bump);
        var gain = Lag.kr(amp, 1.2) + (0.11 * EnvGen.kr(Env([0, 1, 0], [0, 1.5], -3), t_bump));
        var sig = LPF.ar(Saw.ar(freqs).sum * 0.3, 650 + (1750 * bump));
        Out.ar(~fx, (sig * gain) ! 2);
    }).add;

    // echo + limiter on everything
    SynthDef(\fx, { |out = 0|
        var dry = In.ar(~fx, 2);
        var wet = CombL.ar(dry, 0.5, 0.32, 1.83) * 0.25;
        Out.ar(out, Limiter.ar((dry * 0.8) + wet, 0.9, 0.01));
    }).add;

    s.sync;
    s.sendMsg(\g_new, 100, 0, 1);                      // group 100: all notes
    s.sendMsg(\s_new, \fx, 3000, 3, 100);              // effects run after group 100
    s.sendMsg(\s_new, \pad, 2000, 0, 100, \amp, 0);    // drone, controlled by Python
    s.sync;
    File.use("/tmp/sounds_ready", "w", { |f| f.write("ok") });
    "SOUNDS READY".postln;
};
