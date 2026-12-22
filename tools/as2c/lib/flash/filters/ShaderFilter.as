// flash.filters.ShaderFilter: a filter made by a Pixel Bender Shader. ADAPTATION: no Pixel Bender on the
// console (flash.display.Shader): the picture is left as it is.
package flash.filters
{
	import flash.display.BitmapData;
	import flash.display.Shader;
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
			return new ShaderFilter(shader);
		}

		override public function applyTo(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point):void
		{
			target.copyPixels(source, sourceRect, destPoint, null, null, false);
		}
	}
}
