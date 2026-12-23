// flash.text.engine.GroupElement: elements one after the other, as one.
package flash.text.engine
{
	import flash.events.EventDispatcher;

	public final class GroupElement extends ContentElement
	{
		private var _elements:Vector.<ContentElement> = new Vector.<ContentElement>();

		public function GroupElement(elements:Vector.<ContentElement> = null, elementFormat:ElementFormat = null, eventMirror:EventDispatcher = null,
			textRotation:String = "rotate0")
		{
			super(elementFormat, eventMirror, textRotation);
			if (elements != null)
				setElements(elements);
		}

		override public function get rawText():String
		{
			var out:String = "";
			for (var i:int = 0; i < _elements.length; i++)
				if (_elements[i].rawText != null)
					out += _elements[i].rawText;
			return out;
		}

		public function get elementCount():int { return _elements.length; }

		private static function outside(is_:Boolean):void
		{
			if (is_)
				throw new RangeError("Error #2006: The supplied index is out of bounds.", 2006);
		}

		public function getElementAt(index:int):ContentElement
		{
			outside(index < 0 || index >= _elements.length);
			return _elements[index];
		}

		public function getElementIndex(element:ContentElement):int { return _elements.indexOf(element); }

		private static function lengthOf(e:ContentElement):int { return e.rawText == null ? 0 : e.rawText.length; }

		public function getElementAtCharIndex(charIndex:int):ContentElement
		{
			var at:int = 0;
			for (var i:int = 0; i < _elements.length; i++) {
				at += lengthOf(_elements[i]);
				if (charIndex >= 0 && charIndex < at)
					return _elements[i];
			}
			return null;
		}

		// where that element's characters begin among this one's
		public function placeOf(element:ContentElement):int
		{
			var at:int = 0;
			for (var i:int = 0; i < _elements.length && _elements[i] != element; i++)
				at += lengthOf(_elements[i]);
			return at;
		}

		override public function leaves(into:Array):void
		{
			for (var i:int = 0; i < _elements.length; i++)
				_elements[i].leaves(into);
		}

		private function take(element:ContentElement):void
		{
			if (element == null || element._group != null || element._block != null || element == this)
				throw new ArgumentError("Error #2004: One of the parameters is invalid.", 2004);
			element._group = this;
		}

		public function setElements(value:Vector.<ContentElement>):void
		{
			replaceElements(0, _elements.length, value);
		}

		// the elements from beginIndex to before endIndex go (they are given back), the new ones take their place
		public function replaceElements(beginIndex:int, endIndex:int, newElements:Vector.<ContentElement>):Vector.<ContentElement>
		{
			outside(beginIndex < 0 || endIndex < beginIndex || endIndex > _elements.length);
			var at:int = beginIndex < _elements.length ? placeOf(_elements[beginIndex]) : lengthOf(this), i:int;
			var gone:Vector.<ContentElement> = _elements.slice(beginIndex, endIndex);
			for (i = 0; i < gone.length; i++)
				gone[i]._group = null;
			var now:Vector.<ContentElement> = _elements.slice(0, beginIndex);
			for (i = 0; newElements != null && i < newElements.length; i++) {
				take(newElements[i]);
				now.push(newElements[i]);
			}
			for (i = endIndex; i < _elements.length; i++)
				now.push(_elements[i]);
			_elements = now;
			changed(at);
			return gone;
		}

		// these elements become one group in their place
		public function groupElements(beginIndex:int, endIndex:int):GroupElement
		{
			var group:GroupElement = new GroupElement(null, elementFormat);
			group.setElements(replaceElements(beginIndex, endIndex, null));
			replaceElements(beginIndex, beginIndex, Vector.<ContentElement>([group]));
			return group;
		}

		public function ungroupElements(groupIndex:int):void
		{
			var group:GroupElement = getElementAt(groupIndex) as GroupElement;
			if (group == null)
				return;
			var inside:Vector.<ContentElement> = group.replaceElements(0, group.elementCount, null);
			replaceElements(groupIndex, groupIndex + 1, inside);
		}

		// TextElements become one, with the first one's format
		public function mergeTextElements(beginIndex:int, endIndex:int):TextElement
		{
			outside(beginIndex < 0 || endIndex <= beginIndex || endIndex > _elements.length);
			var text:String = "";
			for (var i:int = beginIndex; i < endIndex; i++) {
				if (!(_elements[i] is TextElement))
					throw new ArgumentError("Error #2004: One of the parameters is invalid.", 2004);
				text += _elements[i].rawText == null ? "" : _elements[i].rawText;
			}
			var out:TextElement = new TextElement(text, _elements[beginIndex].elementFormat, _elements[beginIndex].eventMirror);
			replaceElements(beginIndex, endIndex, Vector.<ContentElement>([out]));
			return out;
		}

		// the text from splitIndex on becomes an element of its own, after it
		public function splitTextElement(elementIndex:int, splitIndex:int):TextElement
		{
			var from:TextElement = getElementAt(elementIndex) as TextElement;
			if (from == null)
				throw new ArgumentError("Error #2004: One of the parameters is invalid.", 2004);
			outside(splitIndex < 0 || splitIndex > lengthOf(from));
			var rest:TextElement = new TextElement(from.text.substring(splitIndex), from.elementFormat, from.eventMirror);
			from.text = from.text.substring(0, splitIndex);
			replaceElements(elementIndex + 1, elementIndex + 1, Vector.<ContentElement>([rest]));
			return rest;
		}
	}
}
