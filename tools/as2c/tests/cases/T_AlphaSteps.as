package {
	import flash.display.Sprite;

	/** 2026-12-24: alpha was kept as it was set. In Flash it is a whole number of 1/256ths: OpenFL's test_alpha (tests/displayobject/src/
	 * DisplayObjectTest.hx, MIT) has the first four values for Flash and runs in Adobe AIR as well. The fade follows from them. */
	public class T_AlphaSteps {
		public static function run():void {
			var s:Sprite = new Sprite();
			trace(s.alpha);
			s.alpha = 0.732;
			trace(s.alpha);
			s.alpha = 1.321;
			trace(s.alpha);
			s.alpha = -1.432;
			trace(s.alpha);
			s.alpha = NaN;
			trace(s.alpha);
			s.alpha = 1;
			var n:int = 0;
			while (s.alpha > 0) {
				s.alpha -= 0.1;
				n++;
			}
			trace(n, s.alpha);
			s.alpha = 0;
			for (n = 0; n < 100; n++)
				s.alpha += 0.003; // less than 1/256: it never leaves 0
			trace(s.alpha);
			var any:* = s;
			any.alpha = 0.5;
			trace(s.alpha, any.alpha);
		}
	}
}
