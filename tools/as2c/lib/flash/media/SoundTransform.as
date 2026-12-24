package flash.media
{
	public final class SoundTransform
	{
		public var volume:Number;
		public var pan:Number;
		public var leftToLeft:Number = 1;
		public var leftToRight:Number = 0;
		public var rightToLeft:Number = 0;
		public var rightToRight:Number = 1;

		public function SoundTransform(vol:Number = 1, panning:Number = 0)
		{
			volume = vol;
			pan = panning;
		}

		// what an object's soundTransform gives and takes in Flash: a copy, never the object's own
		public static function copyOf(t:SoundTransform):SoundTransform
		{
			var c:SoundTransform = new SoundTransform();
			if (t != null) {
				c.volume = t.volume;
				c.pan = t.pan;
				c.leftToLeft = t.leftToLeft;
				c.leftToRight = t.leftToRight;
				c.rightToLeft = t.rightToLeft;
				c.rightToRight = t.rightToRight;
			}
			return c;
		}

		// what is kept when a program sets one: whole hundredths, cut. A pan is kept as the two sides' square roots, and read back
		// from the left one (recorded in Adobe AIR: swf2es, tests/player sprite-sound: 0.9583, -0.333 read 0.95, -0.3224999999999998)
		public static function kept(t:SoundTransform):SoundTransform
		{
			if (t == null)
				throw new TypeError("Error #2007: Parameter soundTransform must be non-null.", 2007);
			var c:SoundTransform = copyOf(t);
			if (c.pan != 0 && c.leftToLeft == 1 && c.rightToRight == 1) {
				c.leftToLeft = Math.sqrt(1 - c.pan);
				c.rightToRight = Math.sqrt(1 + c.pan);
			}
			c.volume = int(c.volume * 100) / 100;
			c.leftToLeft = int(c.leftToLeft * 100) / 100;
			c.leftToRight = int(c.leftToRight * 100) / 100;
			c.rightToLeft = int(c.rightToLeft * 100) / 100;
			c.rightToRight = int(c.rightToRight * 100) / 100;
			if (c.pan != 0)
				c.pan = 1 - c.leftToLeft * c.leftToLeft;
			return c;
		}
	}
}
