namespace GameContent
{
    // VM の最初の例題。int と float の四則演算だけで書く（docs/vm-step1.md 参照）。
    // フィールド・new・例外・static フィールドは使わない。this も使わないが、
    // VM の呼び出し方を後で Player と揃えるため、インスタンスメソッドにしておく。
    public class Calculator
    {
        //-------- int の四則演算（+ - * は 2 の補数で折り返す。/ と % は 0 で割らないこと）
        public int AddI(int a, int b) => a + b;
        public int SubI(int a, int b) => a - b;
        public int MulI(int a, int b) => a * b;
        public int DivI(int a, int b) => a / b;
        public int RemI(int a, int b) => a % b;

        //-------- float の四則演算（double に広げず float のまま計算する）
        public float AddF(float a, float b) => a + b;
        public float SubF(float a, float b) => a - b;
        public float MulF(float a, float b) => a * b;
        public float DivF(float a, float b) => a / b;
        public float RemF(float a, float b) => a % b;

        //-------- 組み合わせ（評価スタックが 3 段まで積まれる）
        public int Combine(int a, int b) => (a + b) * (a - b) / b;
        public float CombineF(float a, float b) => (a + b) * (a - b) / b;

        // ローカル変数を使う版。IL に stloc / ldloc が出る（Debug ビルドでは br も出る）
        public int CombineLocal(int a, int b)
        {
            int sum = a + b;
            int diff = a - b;
            int product = sum * diff;
            return product / b;
        }

        // 引数への代入（starg）と符号反転（neg）
        public int NegateTwice(int a)
        {
            a = -a;
            a = a * 2;
            return a;
        }

        //-------- int と float の変換（conv.r4 / conv.i4）
        public float Average(int a, int b) => (a + b) / 2.0f;
        public int Truncate(float f) => (int)f; // 小数点以下を 0 の方向へ切り捨てる
        public float Scale(int count, float unit) => -(count * unit);
    }
}
