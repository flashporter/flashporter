// 2026-12-26: the text of an XML literal is not AS3: an apostrophe, `#`, `é` or a backslash in it stopped the parse, and `//`
// (every web address) made the rest of the line a comment. It was put together from AS3 tokens (parse.py scan_xml).
// E4X (ECMA-357) 11.1.4: the literal is the source's text.
package {
    public class T_XmlLiteralText {
        private static function pair(a:int, b:int):String { return a < b ? "{less}" : "not less"; }

        public static function run():void {
            trace(<a>I've got it</a>);
            trace(<a>it's one, it's two   spaces</a>);
            trace(<a>http://example.com/a?b=1#c</a>);
            trace(<a>50% #1: C:\dir `x` ~ ^</a>.text().length());
            trace(<a>ağaç, élan, 日本</a>);
            trace(<a b='//x' c = "it's {no value}">/* no comment */</a>.toXMLString());
            var n:int = 3;
            var x:XML = <list url={"http://" + n}>
                <item id={n}>it's {pair(1, 2)} and {<b>an "inner" one's {n}</b>}</item>
                <!-- it's <a> comment -->
                <item/>
            </list>;
            trace(x.@url, x.item.length(), x.item[0].@id);
            trace(x.item[0].b.text());
            trace(n<4, n>2);
            var v:Vector.<int> = new <int>[1, 2];
            trace(v.length);
        }
    }
}
