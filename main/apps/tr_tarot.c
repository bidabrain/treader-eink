/*
 * SPDX-FileCopyrightText: 2026 Treader contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：今日塔罗的牌义表和选牌，见 tr_tarot.h。
 *
 * English: The daily tarot meaning table and the daily draw; see tr_tarot.h.
 */

#include "tr_tarot.h"

#include <stdint.h>
#include <time.h>

#include "esp_mac.h"
#include "nvs.h"
#include "tr_time.h"
#include "tr_i18n.h"

#define NVS_NS "treader"
#define NVS_KEY "tarot_pick"
#define CARD_COUNT 78

/* ---- 牌义 / Meanings ---- */

// 大阿卡那 0～21，然后权杖、圣杯、宝剑、星币各 14 张（王牌到十、侍从、骑士、王后、国王）。
// Major arcana 0-21, then 14 each of Wands, Cups, Swords and Pentacles (Ace to Ten, Page, Knight, Queen, King).
static const tr_tarot_card_t CARDS[CARD_COUNT] = {
    {N_("愚者"), "The Fool", {N_("BEGINNINGS · FREEDOM"), N_("HESITATION · RISK")},
     {N_("新的旅程正在开始，放下包袱。"), N_("冲动之前，先看清脚下的路。")},
     {N_("迈出第一步就好。"), N_("慢一点再出发。")}},
    {N_("魔术师"), "The Magician", {N_("WILL · SKILL"), N_("DOUBT · SCATTER")},
     {N_("你手里已有需要的一切。"), N_("精力分散，事情难有进展。")},
     {N_("专注做好一件事。"), N_("先理清手头的事。")}},
    {N_("女祭司"), "The High Priestess", {N_("INTUITION · SILENCE"), N_("NOISE · DOUBT")},
     {N_("答案在安静处，听听内心。"), N_("外界太吵，你听不清自己。")},
     {N_("少说多听。"), N_("给自己一点独处。")}},
    {N_("皇后"), "The Empress", {N_("ABUNDANCE · CARE"), N_("NEGLECT · EXCESS")},
     {N_("付出的关心正在开花结果。"), N_("照顾别人时，别忘了自己。")},
     {N_("好好照顾自己。"), N_("留一点给自己。")}},
    {N_("皇帝"), "The Emperor", {N_("ORDER · STRUCTURE"), N_("RIGIDITY · CONTROL")},
     {N_("定好规则，事情会更稳。"), N_("抓得太紧，反而失去控制。")},
     {N_("做个清楚的计划。"), N_("试着放手一点。")}},
    {N_("教皇"), "The Hierophant", {N_("TRADITION · LEARNING"), N_("REBELLION · NEW PATHS")},
     {N_("向有经验的人请教会有收获。"), N_("老办法不一定适合现在的你。")},
     {N_("听听前辈的意见。"), N_("走自己的路。")}},
    {N_("恋人"), "The Lovers", {N_("CHOICE · HARMONY"), N_("IMBALANCE · INDECISION")},
     {N_("用心做出选择，关系会更近。"), N_("心意不一，先和自己对话。")},
     {N_("真诚地表达。"), N_("想清楚再决定。")}},
    {N_("战车"), "The Chariot", {N_("DRIVE · VICTORY"), N_("DRIFT · DELAY")},
     {N_("坚定方向，你会冲过难关。"), N_("方向不明，力气用错了地方。")},
     {N_("一鼓作气。"), N_("先定好目标。")}},
    {N_("力量"), "Strength", {N_("COURAGE · PATIENCE"), N_("SELF-DOUBT · FATIGUE")},
     {N_("温柔的坚持比蛮力更有用。"), N_("别怀疑自己，你比想的强。")},
     {N_("耐心对待难事。"), N_("休息后再试。")}},
    {N_("隐士"), "The Hermit", {N_("REFLECTION · SOLITUDE"), N_("ISOLATION · WITHDRAWAL")},
     {N_("独处让你看清方向。"), N_("躲得太久，该出来走走了。")},
     {N_("读几页书，想一想。"), N_("联系一位老朋友。")}},
    {N_("命运之轮"), "Wheel of Fortune", {N_("CHANGE · LUCK"), N_("SETBACK · RESISTANCE")},
     {N_("转机正在到来，顺势而行。"), N_("运气起伏，稳住心态。")},
     {N_("抓住眼前的机会。"), N_("别急，等一等。")}},
    {N_("正义"), "Justice", {N_("FAIRNESS · TRUTH"), N_("BIAS · AVOIDANCE")},
     {N_("公平对待，结果会让人满意。"), N_("有些事还没说清，别回避。")},
     {N_("实话实说。"), N_("面对该负的责任。")}},
    {N_("倒吊人"), "The Hanged Man", {N_("PAUSE · NEW VIEW"), N_("STALLING · RESISTANCE")},
     {N_("停一停，换个角度看问题。"), N_("原地等待太久，该行动了。")},
     {N_("先放下，不急。"), N_("做个小决定。")}},
    {N_("死神"), "Death", {N_("ENDING · RENEWAL"), N_("CLINGING · FEAR")},
     {N_("旧的结束，新的才会开始。"), N_("不肯放手，让你停在原地。")},
     {N_("清理一件旧事。"), N_("试着告别过去。")}},
    {N_("节制"), "Temperance", {N_("BALANCE · MODERATION"), N_("EXCESS · HASTE")},
     {N_("慢慢调和，一切会刚刚好。"), N_("节奏太乱，需要找回平衡。")},
     {N_("凡事留有余地。"), N_("规律作息。")}},
    {N_("恶魔"), "The Devil", {N_("TEMPTATION · ATTACHMENT"), N_("RELEASE · CLARITY")},
     {N_("小心让你上瘾的东西。"), N_("你正在挣脱束缚，继续。")},
     {N_("少看一会手机。"), N_("坚持好习惯。")}},
    {N_("高塔"), "The Tower", {N_("UPHEAVAL · REVEAL"), N_("AVERTED · DELAY")},
     {N_("突然的变化会带来真相。"), N_("危机可以避开，早做准备。")},
     {N_("保持冷静。"), N_("检查身边的隐患。")}},
    {N_("星星"), "The Star", {N_("HOPE · FAITH"), N_("DOUBT · WEARINESS")},
     {N_("保持耐心，新的机会正在靠近。"), N_("暂时失望，希望并没有走远。")},
     {N_("相信直觉，勇敢尝试。"), N_("给自己一点鼓励。")}},
    {N_("月亮"), "The Moon", {N_("INTUITION · DREAMS"), N_("CONFUSION · CLARITY")},
     {N_("事情未明，别急着下结论。"), N_("迷雾正在散去，真相浮现。")},
     {N_("相信感觉，慢慢看。"), N_("把担心写下来。")}},
    {N_("太阳"), "The Sun", {N_("JOY · SUCCESS"), N_("DIM · DELAYED JOY")},
     {N_("阳光明媚，今天适合开心。"), N_("好事稍晚一点，但会来的。")},
     {N_("和喜欢的人分享。"), N_("保持乐观。")}},
    {N_("审判"), "Judgement", {N_("AWAKENING · CALLING"), N_("SELF-CRITICISM · DOUBT")},
     {N_("回顾过去，你会听见新的召唤。"), N_("别对自己太苛刻。")},
     {N_("原谅过去的自己。"), N_("看到自己的进步。")}},
    {N_("世界"), "The World", {N_("COMPLETION · WHOLENESS"), N_("UNFINISHED · DELAY")},
     {N_("一段旅程圆满完成。"), N_("只差最后一步，别放弃。")},
     {N_("为自己庆祝一下。"), N_("把收尾做好。")}},
    {N_("权杖王牌"), "Ace of Wands", {N_("INSPIRATION · SPARK"), N_("DELAY · DOUBT")},
     {N_("灵感闪现，马上动手试试。"), N_("热情不足，计划迟迟不动。")},
     {N_("把想法记下来。"), N_("先做最小的一步。")}},
    {N_("权杖二"), "Two of Wands", {N_("PLANNING · VISION"), N_("FEAR · INDECISION")},
     {N_("眼光放远，规划下一步。"), N_("犹豫太久，机会会溜走。")},
     {N_("列一张清单。"), N_("今天就定下来。")}},
    {N_("权杖三"), "Three of Wands", {N_("EXPANSION · PROGRESS"), N_("OBSTACLES · DELAY")},
     {N_("努力有了回音，继续前进。"), N_("进展慢了点，别着急。")},
     {N_("保持节奏。"), N_("调整一下计划。")}},
    {N_("权杖四"), "Four of Wands", {N_("CELEBRATION · HOME"), N_("TENSION · TRANSITION")},
     {N_("适合和家人朋友聚一聚。"), N_("家里有点小摩擦，多体谅。")},
     {N_("约人吃顿饭。"), N_("先说声谢谢。")}},
    {N_("权杖五"), "Five of Wands", {N_("COMPETITION · CLASH"), N_("AVOIDANCE · TRUCE")},
     {N_("意见不同很正常，别动气。"), N_("争吵渐息，可以好好谈谈。")},
     {N_("就事论事。"), N_("主动和解。")}},
    {N_("权杖六"), "Six of Wands", {N_("RECOGNITION · WIN"), N_("EGO · DOUBT")},
     {N_("你的付出会被看见。"), N_("别太在意别人的评价。")},
     {N_("大方接受称赞。"), N_("做好自己。")}},
    {N_("权杖七"), "Seven of Wands", {N_("DEFENSE · RESOLVE"), N_("OVERWHELM · RETREAT")},
     {N_("守住立场，你有理由坚持。"), N_("压力太大时，可以退一步。")},
     {N_("别轻易让步。"), N_("挑重要的守。")}},
    {N_("权杖八"), "Eight of Wands", {N_("SPEED · NEWS"), N_("DELAY · FRUSTRATION")},
     {N_("消息很快到来，事情加速。"), N_("事情卡住了，耐心等待。")},
     {N_("及时回复。"), N_("先做别的事。")}},
    {N_("权杖九"), "Nine of Wands", {N_("RESILIENCE · PERSISTENCE"), N_("EXHAUSTION · DEFENSIVENESS")},
     {N_("快到终点了，再坚持一下。"), N_("太累了，允许自己休息。")},
     {N_("别现在放弃。"), N_("早点睡。")}},
    {N_("权杖十"), "Ten of Wands", {N_("BURDEN · DUTY"), N_("RELIEF · LETTING GO")},
     {N_("担子太重，试着分出去。"), N_("放下一些，脚步会轻松。")},
     {N_("请人帮一把。"), N_("删掉一项待办。")}},
    {N_("权杖侍从"), "Page of Wands", {N_("CURIOSITY · NEWS"), N_("IMPATIENCE · DISTRACTION")},
     {N_("好奇心会带你发现新东西。"), N_("想法太多，难以落地。")},
     {N_("学一点新知识。"), N_("一次只做一件。")}},
    {N_("权杖骑士"), "Knight of Wands", {N_("ADVENTURE · ENERGY"), N_("HASTE · RECKLESSNESS")},
     {N_("充满干劲，适合出发。"), N_("冲得太快，容易出错。")},
     {N_("出去走一走。"), N_("做事前检查一遍。")}},
    {N_("权杖王后"), "Queen of Wands", {N_("CONFIDENCE · WARMTH"), N_("JEALOUSY · INSECURITY")},
     {N_("自信让你闪闪发光。"), N_("别和别人比较。")},
     {N_("大方展示自己。"), N_("欣赏自己的长处。")}},
    {N_("权杖国王"), "King of Wands", {N_("LEADERSHIP · VISION"), N_("IMPULSE · ARROGANCE")},
     {N_("你有带领大家的能力。"), N_("听听别人，别一意孤行。")},
     {N_("主动承担一点。"), N_("多问一句。")}},
    {N_("圣杯王牌"), "Ace of Cups", {N_("LOVE · NEW FEELINGS"), N_("BLOCKED · EMPTY")},
     {N_("心里涌出新的温暖。"), N_("情绪压着，找个出口。")},
     {N_("对人说声谢谢。"), N_("写写日记。")}},
    {N_("圣杯二"), "Two of Cups", {N_("PARTNERSHIP · UNION"), N_("IMBALANCE · TENSION")},
     {N_("两个人的默契正在加深。"), N_("关系有点失衡，沟通一下。")},
     {N_("多陪陪身边人。"), N_("好好聊一聊。")}},
    {N_("圣杯三"), "Three of Cups", {N_("FRIENDSHIP · JOY"), N_("OVERINDULGENCE · GOSSIP")},
     {N_("朋友会带来快乐。"), N_("热闹过后，留点时间给自己。")},
     {N_("联系一位好友。"), N_("少说闲话。")}},
    {N_("圣杯四"), "Four of Cups", {N_("CONTEMPLATION · APATHY"), N_("AWARENESS · NEW INTEREST")},
     {N_("别只盯着缺的，看看拥有的。"), N_("重新提起兴趣，接受邀请。")},
     {N_("数一数小幸福。"), N_("答应一次邀请。")}},
    {N_("圣杯五"), "Five of Cups", {N_("LOSS · REGRET"), N_("ACCEPTANCE · MOVING ON")},
     {N_("失去的已过去，留下的还在。"), N_("伤心慢慢平复，向前看。")},
     {N_("看看还剩什么。"), N_("原谅自己。")}},
    {N_("圣杯六"), "Six of Cups", {N_("NOSTALGIA · KINDNESS"), N_("LIVING IN THE PAST")},
     {N_("温暖的回忆让人安心。"), N_("别困在过去，活在当下。")},
     {N_("翻翻旧照片。"), N_("计划一件新事。")}},
    {N_("圣杯七"), "Seven of Cups", {N_("CHOICES · DREAMS"), N_("CLARITY · FOCUS")},
     {N_("选择太多，挑最实在的。"), N_("幻想散去，目标更清楚。")},
     {N_("分清想要和需要。"), N_("专注一个目标。")}},
    {N_("圣杯八"), "Eight of Cups", {N_("WALKING AWAY · SEARCH"), N_("STAGNATION · FEAR")},
     {N_("该放下不再适合的东西。"), N_("想走又不敢走，再想想。")},
     {N_("勇敢说再见。"), N_("听听内心。")}},
    {N_("圣杯九"), "Nine of Cups", {N_("CONTENTMENT · WISH"), N_("GREED · DISSATISFACTION")},
     {N_("小小的心愿可能实现。"), N_("知足才会快乐。")},
     {N_("许个愿吧。"), N_("少买一样东西。")}},
    {N_("圣杯十"), "Ten of Cups", {N_("HARMONY · FAMILY"), N_("DISCONNECT · STRAIN")},
     {N_("家的温暖是最好的礼物。"), N_("家人之间需要多一点耐心。")},
     {N_("给家人打个电话。"), N_("先听对方说。")}},
    {N_("圣杯侍从"), "Page of Cups", {N_("SENSITIVITY · SURPRISE"), N_("MOODINESS · IMMATURITY")},
     {N_("一个小惊喜在等你。"), N_("情绪起伏大，先稳一稳。")},
     {N_("保持开放的心。"), N_("深呼吸三次。")}},
    {N_("圣杯骑士"), "Knight of Cups", {N_("ROMANCE · INVITATION"), N_("MOODINESS · FANTASY")},
     {N_("一份邀请或心意正在路上。"), N_("别只凭感觉做决定。")},
     {N_("回应别人的好意。"), N_("看看实际情况。")}},
    {N_("圣杯王后"), "Queen of Cups", {N_("COMPASSION · CALM"), N_("OVERWHELM · DEPENDENCE")},
     {N_("你的体贴让人安心。"), N_("照顾好自己的情绪。")},
     {N_("倾听别人的心事。"), N_("留点空间给自己。")}},
    {N_("圣杯国王"), "King of Cups", {N_("BALANCE · DIPLOMACY"), N_("MOODINESS · CONTROL")},
     {N_("冷静处理，情绪不会失控。"), N_("情绪起伏时先别做决定。")},
     {N_("温和地坚持。"), N_("等心平再说。")}},
    {N_("宝剑王牌"), "Ace of Swords", {N_("CLARITY · TRUTH"), N_("CONFUSION · MISJUDGMENT")},
     {N_("思路清晰，适合做决定。"), N_("想法混乱，先别下判断。")},
     {N_("说出真实想法。"), N_("收集更多信息。")}},
    {N_("宝剑二"), "Two of Swords", {N_("STALEMATE · CHOICE"), N_("OVERLOAD · RELEASE")},
     {N_("两难之间，先停一停。"), N_("信息太多，选一个就好。")},
     {N_("列出利弊。"), N_("相信第一感觉。")}},
    {N_("宝剑三"), "Three of Swords", {N_("HEARTBREAK · SORROW"), N_("HEALING · FORGIVENESS")},
     {N_("难过是正常的，允许自己哭。"), N_("伤口在慢慢愈合。")},
     {N_("找人倾诉。"), N_("原谅一个人。")}},
    {N_("宝剑四"), "Four of Swords", {N_("REST · RECOVERY"), N_("RESTLESSNESS · BURNOUT")},
     {N_("休息是为了走更远。"), N_("再不休息会累坏的。")},
     {N_("今天早点休息。"), N_("放下工作一会。")}},
    {N_("宝剑五"), "Five of Swords", {N_("CONFLICT · TENSION"), N_("RECONCILIATION · LESSON")},
     {N_("赢了争论，可能输了关系。"), N_("争执过去，可以和好了。")},
     {N_("退一步海阔天空。"), N_("先道个歉。")}},
    {N_("宝剑六"), "Six of Swords", {N_("TRANSITION · MOVING ON"), N_("RESISTANCE · BAGGAGE")},
     {N_("离开困境，慢慢变好。"), N_("放不下的事拖住了你。")},
     {N_("向前看。"), N_("整理一下思绪。")}},
    {N_("宝剑七"), "Seven of Swords", {N_("STRATEGY · CAUTION"), N_("CONFESSION · CONSCIENCE")},
     {N_("做事讲方法，也要讲诚信。"), N_("坦白比隐瞒更轻松。")},
     {N_("留心细节。"), N_("说出实情。")}},
    {N_("宝剑八"), "Eight of Swords", {N_("RESTRICTION · FEAR"), N_("FREEDOM · NEW VIEW")},
     {N_("困住你的多是想法本身。"), N_("束缚正在松开，你自由了。")},
     {N_("换个想法试试。"), N_("迈出一小步。")}},
    {N_("宝剑九"), "Nine of Swords", {N_("WORRY · ANXIETY"), N_("HOPE · RELIEF")},
     {N_("担心的事多半不会发生。"), N_("焦虑在减轻，情况在好转。")},
     {N_("睡前别想太多。"), N_("跟人聊聊。")}},
    {N_("宝剑十"), "Ten of Swords", {N_("ENDING · LOW POINT"), N_("RECOVERY · RISING")},
     {N_("最难的时候已经过去。"), N_("从谷底慢慢爬起来。")},
     {N_("善待自己。"), N_("一步一步来。")}},
    {N_("宝剑侍从"), "Page of Swords", {N_("CURIOSITY · ALERTNESS"), N_("GOSSIP · HASTE")},
     {N_("多问多看，会有发现。"), N_("说话前想一想。")},
     {N_("保持好奇。"), N_("少评论别人。")}},
    {N_("宝剑骑士"), "Knight of Swords", {N_("AMBITION · ACTION"), N_("IMPULSE · CARELESSNESS")},
     {N_("目标明确，快速行动。"), N_("急躁容易伤人伤己。")},
     {N_("说做就做。"), N_("放慢语速。")}},
    {N_("宝剑王后"), "Queen of Swords", {N_("CLARITY · INDEPENDENCE"), N_("COLDNESS · BITTERNESS")},
     {N_("清醒独立，看得很透。"), N_("别让过去的伤变成冷漠。")},
     {N_("直接但温和地说。"), N_("放软一点。")}},
    {N_("宝剑国王"), "King of Swords", {N_("AUTHORITY · REASON"), N_("HARSHNESS · MISUSE")},
     {N_("理性判断会帮你解决问题。"), N_("讲理也要讲人情。")},
     {N_("用事实说话。"), N_("体谅对方。")}},
    {N_("星币王牌"), "Ace of Pentacles", {N_("OPPORTUNITY · PROSPERITY"), N_("MISSED CHANCE · POOR PLAN")},
     {N_("一个实际的机会出现了。"), N_("计划不够实际，再算一算。")},
     {N_("认真把握。"), N_("检查预算。")}},
    {N_("星币二"), "Two of Pentacles", {N_("BALANCE · ADAPT"), N_("OVERLOAD · DISORDER")},
     {N_("灵活应对，事事兼顾。"), N_("事情太多，顾此失彼。")},
     {N_("排好先后顺序。"), N_("推掉一件事。")}},
    {N_("星币三"), "Three of Pentacles", {N_("TEAMWORK · CRAFT"), N_("DISCORD · SLOPPINESS")},
     {N_("合作会让事情更好。"), N_("配合不顺，先对齐目标。")},
     {N_("听听同伴的意见。"), N_("把分工说清楚。")}},
    {N_("星币四"), "Four of Pentacles", {N_("SECURITY · SAVING"), N_("GREED · RELEASE")},
     {N_("守住所得，稳中求进。"), N_("握得太紧，反而失去。")},
     {N_("存一点钱。"), N_("大方一点。")}},
    {N_("星币五"), "Five of Pentacles", {N_("HARDSHIP · WORRY"), N_("RECOVERY · HELP")},
     {N_("困难只是暂时的，别怕求助。"), N_("最难的日子正在过去。")},
     {N_("接受帮助。"), N_("感谢帮过你的人。")}},
    {N_("星币六"), "Six of Pentacles", {N_("GENEROSITY · SHARING"), N_("DEBT · IMBALANCE")},
     {N_("给予和接受都是福气。"), N_("付出要量力而行。")},
     {N_("帮别人一个小忙。"), N_("别勉强自己。")}},
    {N_("星币七"), "Seven of Pentacles", {N_("PATIENCE · INVESTMENT"), N_("IMPATIENCE · WASTE")},
     {N_("耕耘还需时间，耐心等待。"), N_("别急着看结果。")},
     {N_("坚持每天一点。"), N_("调整方法。")}},
    {N_("星币八"), "Eight of Pentacles", {N_("DILIGENCE · SKILL"), N_("PERFECTIONISM · BOREDOM")},
     {N_("专注练习，手艺会更好。"), N_("别追求完美，完成更重要。")},
     {N_("把一件事做精。"), N_("先做完再做好。")}},
    {N_("星币九"), "Nine of Pentacles", {N_("INDEPENDENCE · REWARD"), N_("OVERWORK · SHALLOW")},
     {N_("努力换来了自在的生活。"), N_("别只顾工作，生活也重要。")},
     {N_("犒劳一下自己。"), N_("给生活留时间。")}},
    {N_("星币十"), "Ten of Pentacles", {N_("LEGACY · STABILITY"), N_("INSTABILITY · LOSS")},
     {N_("长久的积累带来安稳。"), N_("家里的财务要多留心。")},
     {N_("想想长远的事。"), N_("记一记账。")}},
    {N_("星币侍从"), "Page of Pentacles", {N_("LEARNING · FOCUS"), N_("LAZINESS · DELAY")},
     {N_("适合学一项新技能。"), N_("拖延会让事情更难。")},
     {N_("开始一门课。"), N_("现在就开始。")}},
    {N_("星币骑士"), "Knight of Pentacles", {N_("STEADY · DILIGENT"), N_("STUCK · DULL")},
     {N_("稳扎稳打，必有收获。"), N_("太按部就班，缺少变化。")},
     {N_("按计划推进。"), N_("换个新方式。")}},
    {N_("星币王后"), "Queen of Pentacles", {N_("NURTURING · PRACTICAL"), N_("SELF-NEGLECT · WORRY")},
     {N_("把日子过好，就是成就。"), N_("照顾家人，也要照顾自己。")},
     {N_("做一顿好吃的。"), N_("给自己放个假。")}},
    {N_("星币国王"), "King of Pentacles", {N_("SECURITY · SUCCESS"), N_("MATERIALISM · RIGIDITY")},
     {N_("踏实经营，成果稳定。"), N_("别只看钱，也看人情。")},
     {N_("守住好习惯。"), N_("关心身边人。")}},
};

/* ---- 选牌 / The draw ---- */

// 日期和设备 MAC 混成一个数：同一天同一台设备不变，不同设备不同。/ Mix the date and the device MAC: fixed for one
// device on one day, different across devices.
static uint32_t day_hash(uint32_t day) {
    uint8_t mac[6] = {0};
    (void)esp_read_mac(mac, ESP_MAC_BASE);
    uint32_t h = 2166136261u;
    for (int i = 0; i < 6; i++) h = (h ^ mac[i]) * 16777619u;
    for (int i = 0; i < 4; i++) h = (h ^ ((day >> (8 * i)) & 0xff)) * 16777619u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    return h;
}

bool tr_tarot_today(tr_tarot_pick_t* out) {
    // 记下的结果：高 24 位是日期 yyyymmdd 减 20000000，低 8 位是牌号乘 2 加逆位。/ The stored result: the date as
    // yyyymmdd minus 20000000 in the top 24 bits, card times 2 plus reversed in the low 8.
    uint32_t saved = 0;
    nvs_handle_t h;
    bool have = false;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        have = nvs_get_u32(h, NVS_KEY, &saved) == ESP_OK && (saved & 0xff) < CARD_COUNT * 2;
        nvs_close(h);
    }
    if (tr_time_valid()) {
        const time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        const uint32_t day = (uint32_t)(tm.tm_year + 1900) * 10000u + (uint32_t)(tm.tm_mon + 1) * 100u +
                             (uint32_t)tm.tm_mday;
        if (!have || (saved >> 8) != day - 20000000u) {
            const uint32_t hash = day_hash(day);
            saved = (day - 20000000u) << 8 | ((hash % CARD_COUNT) * 2 + ((hash >> 16) & 1));
            have = true;
            if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
                if (nvs_set_u32(h, NVS_KEY, saved) == ESP_OK) nvs_commit(h);
                nvs_close(h);
            }
        }
    }
    if (!have) return false;
    out->index = (int)((saved & 0xff) / 2);
    out->reversed = saved & 1;
    out->card = &CARDS[out->index];
    return true;
}
