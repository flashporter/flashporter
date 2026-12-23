// flash.text.engine.TextLineMirrorRegion: the part of a line that an element with an eventMirror takes: that object hears its mouse events.
package flash.text.engine
{
	import flash.events.EventDispatcher;
	import flash.geom.Rectangle;

	public final class TextLineMirrorRegion
	{
		private var _line:TextLine;
		private var _element:ContentElement;
		private var _bounds:Rectangle;
		public var _next:TextLineMirrorRegion;
		public var _previous:TextLineMirrorRegion;

		public function TextLineMirrorRegion(line:TextLine = null, element:ContentElement = null, bounds:Rectangle = null)
		{
			_line = line;
			_element = element;
			_bounds = bounds;
		}

		public function get textLine():TextLine { return _line; }
		public function get element():ContentElement { return _element; }
		public function get mirror():EventDispatcher { return _element.eventMirror; }
		public function get bounds():Rectangle { return _bounds; }
		public function get nextRegion():TextLineMirrorRegion { return _next; }
		public function get previousRegion():TextLineMirrorRegion { return _previous; }
	}
}
