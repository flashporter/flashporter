// flash.filters.ShaderFilter: applies a Pixel Bender Shader to a BitmapData via the engine's
// PBJ runtime / AOT-compiled C kernels (flash/pbj.c, tools/as2c/pbj2c.py).
package flash.filters
{
	import flash.display.BitmapData;
	import flash.display.Shader;
	import flash.display.ShaderJobNative;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public class ShaderFilter extends BitmapFilter
	{
		public var shader:Shader;
		public var leftExtension:int;
		public var topExtension:int;
		public var rightExtension:int;
		public var bottomExtension:int;

		public function ShaderFilter(shader:Shader = null)
		{
			this.shader = shader;
		}

		override public function clone():BitmapFilter
		{
			var f:ShaderFilter = new ShaderFilter(shader);
			f.leftExtension = leftExtension;
			f.topExtension = topExtension;
			f.rightExtension = rightExtension;
			f.bottomExtension = bottomExtension;
			return f;
		}

		override public function padX():int
		{
			var m:int = leftExtension > rightExtension ? leftExtension : rightExtension;
			return m > 0 ? (m < REACH_MOST ? m : REACH_MOST) : 0;
		}

		override public function padY():int
		{
			var m:int = topExtension > bottomExtension ? topExtension : bottomExtension;
			return m > 0 ? (m < REACH_MOST ? m : REACH_MOST) : 0;
		}

		override public function applyTo(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point):void
		{
			if (target == null || source == null || sourceRect == null || destPoint == null)
				return;
			if (shader == null || shader.byteCode == null)
			{
				copyUnfiltered(target, source, sourceRect, destPoint);
				return;
			}
			ShaderJobNative.runFilter(shader.byteCode, shader.data, target, source,
				int(sourceRect.x), int(sourceRect.y), int(sourceRect.width), int(sourceRect.height),
				int(destPoint.x), int(destPoint.y));
		}
	}
}
