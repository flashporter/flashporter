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
	}
}
