package {
	import flash.display.SimpleButton;
	import flash.display.Sprite;
	import flash.media.SoundTransform;

	/** 2026-12-24: Sprite.soundTransform was null, a SimpleButton gave its own. Flash gives a new copy each time: OpenFL's
	 * test_soundTransform (tests/movieclip/src/SimpleButtonTest.hx, MIT), which OpenFL's CI runs in Adobe AIR as well; for a Sprite they are swf2es's
	 * recording of Adobe AIR (tests/player sprite-sound), which has the hundredths and the error as well. */
	public class T_SoundTransformCopies {
		public static function run():void {
			var b:SimpleButton = new SimpleButton(), s:Sprite = new Sprite();
			trace(b.soundTransform != null, b.soundTransform == b.soundTransform, b.soundTransform.volume, b.soundTransform.pan);
			trace(s.soundTransform != null, s.soundTransform == s.soundTransform, s.soundTransform.volume, s.soundTransform.pan);
			var t:SoundTransform = new SoundTransform(0.25, -0.5);
			t.leftToRight = 0.75;
			b.soundTransform = t;
			s.soundTransform = t;
			t.volume = 1;
			b.soundTransform.volume = 1;
			trace(b.soundTransform.volume, b.soundTransform.pan, b.soundTransform.leftToRight);
			trace(s.soundTransform.volume, s.soundTransform.pan, s.soundTransform.leftToRight);
			s.soundTransform = new SoundTransform(1 - 1 / 24, -0.333);
			t = s.soundTransform;
			trace(t.volume, t.pan, t.leftToLeft, t.rightToRight);
			try {
				s.soundTransform = null;
			} catch (e:TypeError) {
				trace(e.errorID);
			}
			trace(s.soundTransform.volume);
		}
	}
}
