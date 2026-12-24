/* @avm1_envelope: a timeline sound's volume envelope (StartSound HasEnvelope): it began and stayed at full volume. The shape
   (straight lines between the points, the first point's level before it, the last one's after it) is Ruffle's EnvelopeSignal, as
   IsaacRecomp has it; not run in Flash Player. */
static Number envelopeVolume, envelopePan;
static bool envelopeOver;
static int envelope_load(const char *name) { (void)name; return 1; }
static int envelope_play(int sound, Number start, int loops, Number volume, Number pan)
{
	(void)sound, (void)start, (void)loops;
	envelopeVolume = volume;
	envelopePan = pan;
	return 5;
}
static void envelope_volume(int voice, Number volume) { envelopeVolume = voice == 5 ? volume : -1; }
static void envelope_pan(int voice, Number pan) { envelopePan = voice == 5 ? pan : -1; }
static bool envelope_finished(int voice) { (void)voice; return envelopeOver; }

static int check_avm1_envelope(int argc, char **argv)
{
	(void)argc, (void)argv;
	/* silent at the start, full after a second, the left channel alone after two, half of both from three on */
	static const uint32_t levels[][3] = {{0, 0, 0}, {44100, 32768, 32768}, {88200, 32768, 0}, {132300, 16384, 16384}};
	static const Avm1SoundEvent events[] = {{1, 3, 0, 1, levels, 4}};
	static const Avm1Sound sound = {.load = envelope_load, .play = envelope_play, .setVolume = envelope_volume, .setPan = envelope_pan,
		.finished = envelope_finished};
	static const int32_t first[] = {0, 0};
	static const unsigned char *const codes[] = {NULL};
	static const uint32_t lengths[] = {0};
	static const Avm1ClipData clips[] = {{0, 1, first, codes, lengths, NULL, NULL, 0, NULL, NULL, 0, events, 1, 0}};
	static const struct { int ms; Number volume, pan; } steps[] = {{0, 0, 0}, {500, 50, 0}, {1000, 100, 0}, {1500, 100, -50}, {2000, 100, -100},
		{3000, 50, 0}, {4000, 50, 0}};
	int32_t clock = As3_fixedClockMs;
	int bad = 0;
	As3_fixedClockMs = 1000;
	Avm1 *vm = Avm1_new();
	vm->sound = &sound;
	Any root = Avm1Movie_new(vm, clips, 1);
	for (unsigned i = 0; i < sizeof steps / sizeof *steps && !bad; i++) {
		As3_fixedClockMs = 1000 + steps[i].ms;
		if (i > 0) { /* (the start sets its own) */
			Avm1Movie_advance(vm, root);
		}
		if (fabs(envelopeVolume - steps[i].volume) > 0.01 || fabs(envelopePan - steps[i].pan) > 0.01) {
			printf("after %d ms: volume %g pan %g, not %g and %g\n", steps[i].ms, envelopeVolume, envelopePan, steps[i].volume, steps[i].pan);
			bad = 1;
		}
	}
	envelopeVolume = 77; /* past its last point it is left alone: the movie may set it now */
	Avm1Movie_advance(vm, root);
	if (!bad && envelopeVolume != 77) {
		printf("an envelope that has ended still sets the volume\n");
		bad = 1;
	}
	As3_fixedClockMs = clock;
	if (!bad) {
		printf("ok\n");
	}
	return bad;
}
