// Not a class of Flash: a filter as a SWF's placement has it (tools/avm1/swf.py Filter), made for a timeline of ActionScript 3
// (SwfTimeline) and of ActionScript 2 (Avm1Flash) alike.
package flash.filters
{
	public final class SwfFilter
	{
		// flags: 1 inner, 2 knockout, 4 the object itself is not shown, 8 on top; a convolution's: 1 clamp, 2 keep the alpha
		public static function make(kind:int, quality:int, flags:int, color:Array, alpha:Array, ratio:Array, v:Array):BitmapFilter
		{
			var inner:Boolean = (flags & 1) != 0, knockout:Boolean = (flags & 2) != 0;
			var type:String = (flags & 8) != 0 ? "full" : (inner ? "inner" : "outer");
			if (kind == 0)
				return new DropShadowFilter(v[0], v[1], color[0], alpha[0], v[2], v[3], v[4], quality, inner, knockout, (flags & 4) != 0);
			if (kind == 1)
				return new BlurFilter(v[0], v[1], quality);
			if (kind == 2)
				return new GlowFilter(color[0], alpha[0], v[0], v[1], v[2], quality, inner, knockout);
			if (kind == 3)
				return new BevelFilter(v[0], v[1], color[0], alpha[0], color[1], alpha[1], v[2], v[3], v[4], quality, type, knockout);
			if (kind == 4)
				return new GradientGlowFilter(v[0], v[1], color, alpha, ratio, v[2], v[3], v[4], quality, type, knockout);
			if (kind == 5)
				return new ConvolutionFilter(v[0], v[1], v.slice(4), v[2], v[3], (flags & 2) != 0, inner, color[0], alpha[0]);
			if (kind == 6)
				return new ColorMatrixFilter(v);
			if (kind == 7)
				return new GradientBevelFilter(v[0], v[1], color, alpha, ratio, v[2], v[3], v[4], quality, type, knockout);
			return null;
		}
	}
}
