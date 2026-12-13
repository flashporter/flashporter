// Exact GC field scanning (AS3_GC_OBJ): numeric-only, inherited pointer/Any, dynamic _dyn, and native-parent fallback.
package {
    import flash.utils.Dictionary;

    public class T_GcExact {
        public static function run():void {
            var num:NumBox = new NumBox();
            num.x = 12.5;
            num.y = -4.25;
            num.n = 7;
            num.ok = true;

            var sub:SubNode = new SubNode();
            sub.id = 99;
            sub.label = "root-" + String(sub.id);
            sub.child = num;
            sub.weight = 3.5;
            sub.items = ["alpha", "beta"];
            sub.sibling = new BaseNode();
            sub.sibling.id = 42;
            sub.sibling.label = "sib";
            sub.extra = {k: "dynVal"};

            var dyn:DynHolder = new DynHolder();
            dyn.count = 5;
            dyn.note = "held-" + String(dyn.count);

            var md:MyDict = new MyDict();
            md.tag = "dictTag";
            var keyObj:NumBox = new NumBox();
            keyObj.n = 11;
            md[keyObj] = "mapped";

            for (var i:int = 0; i < 600; i++) {
                var tmp:SubNode = new SubNode();
                tmp.id = i;
                tmp.label = "tmp-" + String(i);
                tmp.items = [i, i + 1];
                tmp.extra = (i & 1) == 0 ? i : new NumBox();
            }
            sub.extra = new NumBox();
            NumBox(sub.extra).n = 123;
            for (var j:int = 0; j < 400; j++) {
                var tmp2:NumBox = new NumBox();
                tmp2.x = j;
            }

            trace(sub.id, sub.label, sub.child.x, sub.child.y, sub.child.n, sub.child.ok);
            trace(sub.weight, sub.items.join(","), sub.sibling.id, sub.sibling.label, NumBox(sub.extra).n);
            trace(dyn.count, dyn.note);
            trace(md.tag, md[keyObj]);
        }
    }
}

class NumBox {
    public var x:Number = 0;
    public var y:Number = 0;
    public var n:int = 0;
    public var ok:Boolean = false;
}

class BaseNode {
    public var id:int = 0;
    public var label:String = "";
    public var extra:* = null;
    public var child:NumBox = null;
}

class SubNode extends BaseNode {
    public var weight:Number = 0;
    public var items:Array = null;
    public var sibling:BaseNode = null;
}

dynamic class DynHolder {
    public var count:int = 0;
}

dynamic class MyDict extends Dictionary {
    public var tag:String = "";
}
