// 2026-12-24: the filters that Flash's editor puts on an instance (PlaceObject3) or on a button's state were read past: a glowing
// title or a shadow under a panel was missing in an AS3 game. The SWF is tests/timeline_case.py: a glow, a move under it, one of
// each other kind, an empty list. The expected values are the ones in the tags; not run in Flash Player.
package {
	import flash.display.BitmapData;
	import flash.display.DisplayObject;
	import flash.display.MovieClip;
	import flash.display.SimpleButton;
	import flash.display.Sprite;
	import flash.display.SwfTimeline;
	import flash.filters.*;

	public class T_SwfFilterList {
		private static function r(v:Number):Number { return Math.round(v * 100) / 100; }

		public static function run():void {
			var m:MovieClip = SwfTimeline.create(21) as MovieClip;
			var o:DisplayObject = m.getChildAt(0);
			var g:GlowFilter = o.filters[0] as GlowFilter;
			trace(o.filters.length, g.color.toString(16), g.alpha, g.blurX, g.blurY, g.strength, g.quality, g.inner, g.knockout);
			// it is drawn: green outside of the square at 20, 20, nothing farther away
			var seen:BitmapData = new BitmapData(80, 60, true, 0);
			seen.draw(m);
			var c:uint = seen.getPixel32(19, 30);
			trace((c >>> 24) > 0, (c >> 8 & 255) > 200, (c & 0xFF00FF) == 0, seen.getPixel32(10, 30));
			// the move of frame 2 says nothing of filters: they stay, and the program's change of its own list too
			g.blurX = 9;
			o.filters = [g];
			m.gotoAndStop(2);
			trace(o == m.getChildAt(0), o.x, o.filters.length, o.filters[0].blurX);

			m.gotoAndStop(3);
			trace(o.filters.length);
			var s:DropShadowFilter = o.filters[0];
			trace(s.distance, r(s.angle), s.color.toString(16), r(s.alpha), s.blurX, s.blurY, s.strength, s.quality, s.inner, s.knockout, s.hideObject);
			var b:BlurFilter = o.filters[1];
			trace(b.blurX, b.blurY, b.quality);
			var e:BevelFilter = o.filters[2];
			trace(e.distance, r(e.angle), e.highlightColor.toString(16), e.shadowColor.toString(16), e.blurX, e.blurY, e.strength, e.quality, e.type, e.knockout);
			var gg:GradientGlowFilter = o.filters[3];
			trace(gg.distance, gg.colors.join(), gg.alphas.join(), gg.ratios.join(), gg.blurX, gg.blurY, gg.strength, gg.quality, gg.type);
			var v:ConvolutionFilter = o.filters[4];
			trace(v.matrixX, v.matrixY, v.matrix.join(), v.divisor, v.bias, v.preserveAlpha, v.clamp, v.color.toString(16), v.alpha);
			trace((o.filters[5] as ColorMatrixFilter).matrix.join());
			var gb:GradientBevelFilter = o.filters[6];
			trace(gb.type, gb.ratios.join());
			m.gotoAndStop(4);
			trace(o == m.getChildAt(0), o.filters.length);
			// back again: the program's change is gone with the frame that said something else
			m.gotoAndStop(1);
			trace(o == m.getChildAt(0), o.filters.length, o.filters[0].blurX);

			// a button's state: its first record has a blur, the second none
			var button:SimpleButton = SwfTimeline.create(11) as SimpleButton;
			trace((button.upState as Sprite).getChildAt(0).filters.length, (button.overState as Sprite).getChildAt(0).filters.length);
		}
	}
}
