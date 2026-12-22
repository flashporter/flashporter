// 2026-12-23, Relic of War: the levels' XML objects in an Array, by number and by name. A list whose items are all XML was
// read as an XMLList, so levels["Level1"] gave the children called Level1 (none) and the game waited in its loading screen
package {
    import flash.utils.ByteArray;

    public class T_XmlArrayNames {
        public static function run():void {
            var levels:Array = new Array();
            var names:Array = ["Level2", "Level1"];
            for (var i:int = 0; i < names.length; i++) {
                var x:XML = new XML("<map id='" + i + "'><layer>data" + i + "</layer></map>");
                levels[names[i]] = x;
                levels.push(x);
            }
            var key:String = "Level" + 1;
            var one:XML = levels[key];
            trace(levels.length, one != null, one.@id, one.layer[0]);
            trace(levels["Level3"] == undefined, levels["layer"] == undefined);
            delete levels["Level1"];
            trace(levels["Level1"] == undefined, levels[1].layer);

            // an XMLList is still read by the names of the children
            var root:XML = <r><m><a>1</a></m><m><a>2</a></m></r>;
            var list:* = root.m;
            var name:String = "a";
            trace(list[name].length(), list[name][1]);

            // nothing compressed, nothing thrown: an empty ByteArray stays empty (avmplus ByteArray::UncompressViaZlibVariant)
            var b:ByteArray = new ByteArray();
            b.uncompress();
            trace(b.length);
        }
    }
}
