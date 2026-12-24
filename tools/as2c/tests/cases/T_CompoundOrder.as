// 2026-12-24: x.p += f(), where f changes x.p: Flash reads x.p first, then calls f (a getter and a setter: ByteArray.position)
package {
    import flash.utils.ByteArray;
    public class T_CompoundOrder {
        private var _n:int = 10;
        public var plain:int = 10;
        public function get n():int { return _n; }
        public function set n(v:int):void { _n = v; }
        public function move():int { _n = 50; plain = 50; return 1; }
        public static function run():void {
            var o:T_CompoundOrder = new T_CompoundOrder();
            o.n += o.move();
            trace(o.n);
            o.plain = 10;
            o.plain += o.move();
            trace(o.plain);
            var b:ByteArray = new ByteArray();
            for (var i:int = 0; i < 20; i++)
                b.writeByte(i == 1 ? 3 : 0);
            b.position = 0;
            b.position += b.readUnsignedShort();
            trace(b.position);
            var local:int = 10;
            var f:Function = function():int { local = 50; return 1; };
            local += f();
            trace(local);
        }
    }
}
