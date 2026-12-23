// flash.text.engine (2026-12-23): a line took the whole text whatever width was asked for, was drawn below its baseline, and the elements
// (group, graphic), justifiers, tab stops, atoms and most properties were missing.
package {
	import flash.display.BitmapData;
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.events.EventDispatcher;
	import flash.events.MouseEvent;
	import flash.geom.Rectangle;
	import flash.text.engine.*;

	public class T_TextEngine {
		private static var font:FontDescription = new FontDescription("system");

		private static function raw(l:TextLine):String {
			return l.textBlock.content.rawText.substr(l.textBlockBeginIndex, l.rawTextLength);
		}

		private static function lines(b:TextBlock, width:Number, fit:Boolean = false):void {
			var out:Array = [];
			for (var l:TextLine = b.createTextLine(null, width, 0, fit); l != null; l = b.createTextLine(l, width, 0, fit))
				out.push("[" + raw(l).split("\n").join("\\n") + "]" + (l.textWidth > width ? " wider" : ""));
			trace(out.join(" "), b.textLineCreationResult);
		}

		public static function run():void {
			var f:ElementFormat = new ElementFormat(font, 8);
			var b:TextBlock = new TextBlock(new TextElement("one two-three four\nfive", f));
			var one:Number = b.createTextLine(null).getAtomBounds(1).x; // "o"
			var wide:Number = 0;
			for each (var c:String in "one two-".split(""))
				wide += b.createTextLine(null).getAtomBounds("one two-".indexOf(c)).width;
			lines(b, 1000);
			lines(b, wide);
			lines(b, one * 3);
			lines(b, one * 3, true);
			trace(b.firstLine.previousLine, b.firstLine.nextLine.previousLine == b.firstLine, b.lastLine.nextLine);

			// above the baseline, as wide as it says
			var l:TextLine = b.createTextLine(null);
			trace(l.ascent > 0, l.descent >= 0, l.textHeight == l.ascent + l.descent, l.getBounds(l).y == -l.ascent, l.getBounds(l).width == l.textWidth);
			var pic:BitmapData = new BitmapData(200, 40, false, 0xFFFFFF);
			var s:Sprite = new Sprite();
			l.y = 20;
			s.addChild(l);
			pic.draw(s);
			var ink:Rectangle = pic.getColorBoundsRect(0xFFFFFF, 0xFFFFFF, false);
			trace("ink", ink.y >= 20 - l.ascent, ink.bottom <= 20 + l.descent, ink.y < 20, ink.right <= l.textWidth + 1);

			// justified: the last letter at the edge, not in the last line
			b = new TextBlock(new TextElement("aa bb cc dd ee", f), null, new SpaceJustifier("en", LineJustification.ALL_BUT_LAST));
			l = b.createTextLine(null, one * 9);
			trace(l.unjustifiedTextWidth < l.textWidth, Math.round(l.textWidth) == one * 9, l.specifiedWidth == one * 9);
			l = b.createTextLine(l, one * 9);
			trace(raw(l), l.unjustifiedTextWidth == l.textWidth);

			// parts with formats of their own, a graphic, tabs
			var big:ElementFormat = new ElementFormat(font, 16, 0xFF0000);
			big.baselineShift = 3;
			var box:Shape = new Shape();
			box.graphics.beginFill(0x00FF00);
			box.graphics.drawRect(0, 0, 10, 12);
			var small:TextElement = new TextElement("ab", f), group:GroupElement = new GroupElement(Vector.<ContentElement>([small,
				new GraphicElement(box, 10, 12, f), new TextElement("CD", big), new TextElement("\tx", f)]));
			b = new TextBlock(group, Vector.<TabStop>([new TabStop(TabAlignment.START, 100), new TabStop(TabAlignment.END, 150)]));
			l = b.createTextLine(null);
			trace(l.atomCount, l.hasGraphicElement, l.hasTabs, l.getAtomGraphic(2) == box, box.parent == l, box.x == l.getAtomBounds(2).x, box.y);
			trace(l.getAtomBounds(3).height > l.getAtomBounds(0).height, l.getAtomBounds(6).x, l.getAtomIndexAtCharIndex(9), group.getElementAtCharIndex(3).text);

			// a changed text: which lines are wrong, and once more
			trace(l.validity, b.firstInvalidLine);
			small.replaceText(1, 2, "xyz");
			trace(l.validity, b.firstInvalidLine == l, b.content.rawText.substr(0, 4), group.elementCount);
			var part:TextElement = group.splitTextElement(0, 2);
			trace(small.text, part.text, part.textBlockBeginIndex, group.mergeTextElements(0, 2).text, group.elementCount);
			var inner:GroupElement = group.groupElements(1, 3);
			trace(group.elementCount, inner.elementCount, inner.groupElement == group);
			group.ungroupElements(1);
			trace(group.elementCount, group.getElementAt(1) is GraphicElement);
			var again:TextLine = b.recreateTextLine(l);
			trace(again == l, l.validity, l.atomCount, b.firstLine == l);
			b.releaseLines(l, l);
			trace(l.validity, l.textBlock, b.firstLine);

			// words and errors
			b.content = new TextElement("it's 2 words", f);
			trace(b.findNextWordBoundary(0), b.findNextWordBoundary(4), b.findPreviousWordBoundary(12), b.findNextAtomBoundary(3));
			f.locked = true;
			try {
				f.color = 1;
			} catch (e:Error) {
				trace(e.errorID, f.clone().locked);
			}
			trace(b.createTextLine(null, 5), b.textLineCreationResult);
			trace(TextJustifier.getJustifierForLocale("ja") is EastAsianJustifier, f.getFontMetrics().emBox.height);

			// a mirror hears the mouse on its own part
			var link:EventDispatcher = new EventDispatcher();
			link.addEventListener(MouseEvent.CLICK, function(e:MouseEvent):void { trace("link clicked"); });
			b.content = new GroupElement(Vector.<ContentElement>([new TextElement("see ", f), new TextElement("here", f, link)]));
			l = b.createTextLine(null);
			trace(l.mirrorRegions.length, l.getMirrorRegion(link).bounds.x == l.getAtomBounds(4).x, l.mirrorRegions[0].element.text);
		}
	}
}
