// flash.text.TextSnapshot: the static texts of a clip (DisplayObjectContainer.textSnapshot), one after the other as they lie, as
// they were when it was asked for.
// ADAPTATION: the asset step makes a static text a picture and keeps its characters, not where each one is: the snapshot answers
// as Flash does for a font without character metrics (hitTestTextNearPos: -1, a selection is kept and not drawn), and
// getTextRunInfo has the text's place, without corners, font or colour.
package flash.text
{
	import flash.display.DisplayObject;
	import flash.display.DisplayObjectContainer;
	import flash.geom.Matrix;

	public class TextSnapshot
	{
		private var _text:String = "";
		private var _lineAfter:Array = [];  // by character: a line ends after it
		private var _selected:Array = [];
		private var _from:Array = [];       // by character: the matrix of its text

		public function TextSnapshot()
		{
		}

		// DisplayObjectContainer.textSnapshot
		public static function of(clip:DisplayObjectContainer):TextSnapshot
		{
			var out:TextSnapshot = new TextSnapshot();
			for (var i:int = 0; i < clip.numChildren; i++) {
				var child:DisplayObject = clip.getChildAt(i);
				var text:String = child.staticText();
				if (text != null)
					out.add(text, child.transform.matrix);
			}
			return out;
		}

		private function add(text:String, at:Matrix):void
		{
			if (_text.length > 0)
				_lineAfter[_text.length - 1] = true;
			for (var i:int = 0; i < text.length; i++) {
				if (text.charAt(i) == "\n") {
					if (_text.length > 0)
						_lineAfter[_text.length - 1] = true;
					continue;
				}
				_text += text.charAt(i);
				_lineAfter.push(false);
				_selected.push(false);
				_from.push(at);
			}
		}

		public function get charCount():int { return _text.length; }

		private function first(beginIndex:int):int { return beginIndex < 0 ? 0 : beginIndex; }
		private function end(beginIndex:int, endIndex:int):int
		{
			return Math.min(_text.length, endIndex <= first(beginIndex) ? first(beginIndex) + 1 : endIndex);
		}

		public function findText(beginIndex:int, textToFind:String, caseSensitive:Boolean):int
		{
			if (textToFind == null || textToFind.length == 0 || beginIndex > _text.length)
				return -1;
			return caseSensitive ? _text.indexOf(textToFind, first(beginIndex)) :
				_text.toLowerCase().indexOf(textToFind.toLowerCase(), first(beginIndex));
		}

		private function join(from:int, to:int, lines:Boolean, selectedOnly:Boolean):String
		{
			var out:String = "";
			for (var i:int = from; i < to; i++) {
				if (selectedOnly && !_selected[i])
					continue;
				out += _text.charAt(i);
				if (lines && _lineAfter[i] && i + 1 < to)
					out += "\n";
			}
			return out;
		}

		public function getText(beginIndex:int, endIndex:int, includeLineEndings:Boolean = false):String
		{
			return join(first(beginIndex), end(beginIndex, endIndex), includeLineEndings, false);
		}

		public function getSelectedText(includeLineEndings:Boolean = false):String
		{
			var last:int = _text.length;
			while (last > 0 && !_selected[last - 1])
				last--;
			return join(0, last, includeLineEndings, true);
		}

		public function setSelected(beginIndex:int, endIndex:int, select:Boolean):void
		{
			var to:int = end(beginIndex, endIndex);
			for (var i:int = first(beginIndex); i < to; i++)
				_selected[i] = select;
		}

		public function getSelected(beginIndex:int, endIndex:int):Boolean
		{
			var to:int = end(beginIndex, endIndex);
			for (var i:int = first(beginIndex); i < to; i++)
				if (_selected[i])
					return true;
			return false;
		}

		public function setSelectColor(hexColor:uint = 0xFFFF00):void {}
		public function hitTestTextNearPos(x:Number, y:Number, maxDistance:Number = 0):Number { return -1; }

		public function getTextRunInfo(beginIndex:int, endIndex:int):Array
		{
			var out:Array = [];
			var to:int = end(beginIndex, endIndex);
			for (var i:int = first(beginIndex); i < to; i++) {
				var m:Matrix = _from[i];
				out.push({indexInRun: i, selected: _selected[i], matrix_a: m.a, matrix_b: m.b, matrix_c: m.c, matrix_d: m.d,
					matrix_tx: m.tx, matrix_ty: m.ty});
			}
			return out;
		}
	}
}
