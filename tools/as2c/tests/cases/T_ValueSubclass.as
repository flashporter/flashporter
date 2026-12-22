package
{
	import flash.geom.ColorTransform;

	// 2026-12-19: a game class extending a Flash value struct (Bite Jacker's fl.motion.Color extends
	// ColorTransform): COLORTRANSFORM_FIELDS and ColorTransform_ctor in flash/flash.h for super(...)
	public class T_ValueSubclass
	{
		public static function run():void
		{
			var c:ColoredTransform = new ColoredTransform(1, 0.5, 0.25, 1, 10, 20, 30, 40);
			trace(c is ColorTransform, c.redMultiplier, c.greenMultiplier, c.blueMultiplier, c.alphaMultiplier);
			trace(c.redOffset, c.greenOffset, c.blueOffset, c.alphaOffset);
		}
	}
}

class ColoredTransform extends ColorTransform
{
	public function ColoredTransform(rm:Number, gm:Number, bm:Number, am:Number, ro:Number, go:Number, bo:Number, ao:Number)
	{
		super(rm, gm, bm, am, ro, go, bo, ao);
	}
}
