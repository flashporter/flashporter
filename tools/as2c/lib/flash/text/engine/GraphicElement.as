// flash.text.engine.GraphicElement: a display object that stands in a line like a letter, its bottom on the baseline.
package flash.text.engine
{
	import flash.display.DisplayObject;
	import flash.events.EventDispatcher;

	public final class GraphicElement extends ContentElement
	{
		private var _graphic:DisplayObject;
		private var _width:Number;
		private var _height:Number;

		public function GraphicElement(graphic:DisplayObject = null, elementWidth:Number = 15.0, elementHeight:Number = 15.0,
			elementFormat:ElementFormat = null, eventMirror:EventDispatcher = null, textRotation:String = "rotate0")
		{
			super(elementFormat, eventMirror, textRotation);
			_graphic = graphic;
			_width = elementWidth;
			_height = elementHeight;
		}

		override public function get rawText():String { return String.fromCharCode(GRAPHIC_ELEMENT); }
		override public function get text():String { return null; }

		public function get graphic():DisplayObject { return _graphic; }
		public function set graphic(value:DisplayObject):void { _graphic = value; changed(0); }
		public function get elementWidth():Number { return _width; }
		public function set elementWidth(value:Number):void { _width = value; changed(0); }
		public function get elementHeight():Number { return _height; }
		public function set elementHeight(value:Number):void { _height = value; changed(0); }
	}
}
