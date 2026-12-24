package
{
	import flash.display.BitmapData;
	import flash.display.Sprite;
	import flash.geom.Matrix;
	import flash.geom.Rectangle;
	import flash.text.TextField;
	import flash.text.TextFormat;

	public class ShortTextField extends Sprite
	{
		public function ShortTextField()
		{
			for each (var aa:String in ["normal", "advanced"])
			{
				// A larger parent also exercises draws whose snapshot already fits the overhanging glyph.
				var group:Sprite = new Sprite();
				group.graphics.beginFill(0);
				group.graphics.drawRect(51, 35, 1, 1);
				var field:TextField = new TextField();
				field.embedFonts = true;
				field.antiAliasType = aa;
				field.defaultTextFormat = new TextFormat("Probe", 16, 0x224466);
				field.width = 40;
				field.text = "bc";
				group.addChild(field);
				for each (var h:Number in [3.95, 4, 6, 12, 30])
				{
					field.height = h;
					var bmp:BitmapData = new BitmapData(50, 40, true, 0);
					bmp.draw(field);
					var direct:Rectangle = bmp.getColorBoundsRect(0xff000000, 0, false);
					bmp.fillRect(bmp.rect, 0);
					bmp.draw(group);
					trace(aa, h, direct.bottom, bmp.getColorBoundsRect(0xff000000, 0, false).bottom);
					if (h == 6 || h == 12)
					{
						for each (var scale:Number in [0.5, 2])
						{
							bmp.fillRect(bmp.rect, 0);
							bmp.draw(field, new Matrix(scale, 0, 0, scale));
							trace("scale", scale, bmp.getColorBoundsRect(0xff000000, 0, false).bottom);
						}
					}
				}
				field.height = 12;
				field.x = aa == "normal" ? 0 : 50;
				addChild(field);
			}
		}
	}
}
