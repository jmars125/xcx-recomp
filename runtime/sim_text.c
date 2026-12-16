// Simulated online's own wording (sim_online.c): the game's online tutorials and squad screens talk about other
// players, servers and an online membership. While Simulated online is on, the game reads a copy of its text file in
// which a few lines are ours instead, written for a new player who learns how the simulated squad works.
//
// Only our sentences live here, keyed by the game's table and row ids; the file itself is made at start-up from the
// player's own copy (the game's archive, or the copy a text mod serves), so nothing of the game's is shipped.
//
// The game reads its text file once, at start-up, and keeps it in memory as read. So the file is made in every Online
// mode, with every line that could show in it after the game's own strings and each row's string cell set for the
// mode at start; when the Online mode changes in the run (sim_online.c sim_online_apply), sim_text_refresh points each
// cell in the game's copy at the wording now wanted: four bytes a row, the strings stay where they are. Off and Co-op
// runs show the game's own wording; the load's online prompt (PROMPT lines) is ours in every mode.
//
// Languages: the game keeps one text file per language, bdat/<folder>/common_ms.bdat, with the same table and row ids
// in each, and opens only the one for the language it runs in (Dutch and Portuguese read the Spanish one). Each line
// below has a text per folder, written around the game's own terms in that language (its words for squad, BLADE,
// squad tasks, material tickets, the menu names). A line with no text for a language leaves the game's own line there,
// never the English one: a player then reads the game's wording in their language rather than ours in another. The
// load's online prompt has English text only, so in another language the box keeps the game's two choices.
//
// The text file is a BDAT file: a header, the table offsets, then each table (its own header, columns, hash index,
// rows and last its string table; string cells hold offsets into it). A replaced line is appended to the end of its
// table's string table and the cell points there; the tables after it move down and the offsets follow.
#include "bdat_merge.h"
#include "cfg.h"
#include "host.h"
#include "platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEXT_FILE "common_ms.bdat"   // bdat/<language folder>/common_ms.bdat
#define TIPS 0xA72ADBD0u      // tips and tutorial pages: one row per page (title rows, page rows)
#define SCREENS 0xD4EE20D2u   // menu and screen text

// The game's language folders, in the order of each line's texts.
enum { US, JP, FR, GE, IT, SP, KR, CN, TW, NLANGS };
static const char *const folders[NLANGS] = {"us", "jp", "fr", "ge", "it", "sp", "kr", "cn", "tw"};
_Static_assert(NLANGS == SIM_TEXT_LANGS, "host.h's SIM_TEXT_LANGS counts the folders here");

// Highlight colors as the game's own pages use them.
#define RED "[ST:col p1=red ]"
#define BLUE "[ST:col p1=lightblue ]"

// A row can have two lines: the usual one, and one with hybrid set, written instead while a co-op add-on serves a way
// into a squad (Hybrid, docs/sim-online/coop.md), when "simulated, no internet needed" holds only for the squad simulated
// online still serves (Quick Assignment's). for_world() picks exactly one of the two.
// kind: ALL while simulated online is on. PROMPT: the load's online prompt (sim_online.c sim_prompt_answer), in every
// mode while its patch set is on; PROMPT_COOP / PROMPT_NO_COOP by whether a co-op add-on is present. Where a row has
// several lines for the run as it is, the last one wins (wanted()).
enum { ALL, PROMPT, PROMPT_COOP, PROMPT_NO_COOP };
typedef struct { uint32_t table, row; const char *text[NLANGS]; int hybrid, kind; } Line;

static const Line lines[] = {
    // Tutorial: Intro to Squads (shown by Connect to Server and Change Squad)
    {TIPS, 693422046u, {
        [US] = "Intro to Squads",
        [JP] = "スコードとは？",
        [FR] = "Escouades",
        [GE] = "Trupps",
        [IT] = "Introduzione ai gruppi",
        [SP] = "Las patrullas",
        [KR] = "스쿼드란?",
        [CN] = "特遣队是什么？",
        [TW] = "特遣隊是什麼？",
    }, 0, ALL},
    {TIPS, 1062925838u, {
        [US] = "Joining a " RED "squad" BLUE " links you with " RED "BLADEs" BLUE " across Mira.\n"
               "Your squad shares its tasks and rewards.",
        [JP] = RED "スコード" BLUE "に参加すると、ミラ各地の" RED "ブレイド隊員" BLUE "とつながります。\n"
               "スコードミッションも報酬も、メンバー全員で分かち合います。",
        [FR] = "Rejoindre une " RED "escouade" BLUE ", c'est s'allier à des " RED "agents du BLADE" BLUE "\n"
               "de tout Mira. L'escouade partage ses objectifs et ses récompenses.",
        [GE] = "In einem " RED "Trupp" BLUE " bist du mit " RED "BLADEs" BLUE " aus ganz Mira verbunden.\n"
               "Der Trupp teilt seine Truppaufgaben und Belohnungen.",
        [IT] = "Entrando in un " RED "gruppo" BLUE " ti unisci a " RED "BLADE" BLUE " di tutto Mira.\n"
               "Il gruppo condivide le sue missioni e le ricompense.",
        [SP] = "Formar parte de una " RED "patrulla" BLUE " te une a " RED "BLADE" BLUE " de todo Mira.\n"
               "La patrulla comparte sus encargos y sus recompensas.",
        [KR] = RED "스쿼드" BLUE "에 참가하면 미라 각지의 " RED "블레이드 대원" BLUE "과 연결됩니다.\n"
               "스쿼드 미션도 보수도 멤버 모두가 함께 나눕니다.",
        [CN] = "加入" RED "特遣队" BLUE "后，就能与米拉各地的" RED "异刃队员" BLUE "并肩作战。\n"
               "特遣队要务和报酬都由全体成员共享。",
        [TW] = "加入" RED "特遣隊" BLUE "後，就能與米拉各地的" RED "神劍隊員" BLUE "並肩作戰。\n"
               "特遣隊要務和報酬都由全體成員共享。",
    }, 0, ALL},
    {TIPS, 1947596136u, {
        [US] = "Your squad is simulated on this system.\nNo internet connection is needed.",
        [JP] = "スコードはこの本体の中で\n再現されています。\nインターネット通信は必要ありません。",
        [FR] = "Votre escouade est simulée\nsur ce système. Aucune connexion\nà Internet n'est nécessaire.",
        [GE] = "Dein Trupp wird auf diesem\nSystem simuliert. Eine Internet-\nverbindung ist nicht nötig.",
        [IT] = "Il tuo gruppo è simulato su\nquesto sistema. Non serve una\nconnessione a Internet.",
        [SP] = "Tu patrulla se simula en este\nsistema. No es necesaria una\nconexión a internet.",
        [KR] = "스쿼드는 이 기기 안에서\n재현되고 있습니다.\n인터넷 통신은 필요하지 않습니다.",
        [CN] = "特遣队在本机上模拟运行，\n不需要通过互联网连接。",
        [TW] = "特遣隊在本機上模擬運作，\n不需要使用網路通訊。",
    }, 0, ALL},
    {TIPS, 1947596136u, {
        [US] = "Quick Assignment's squad is simulated\non this system. Other ways to join a\nsquad come from your co-op add-on.",
        [JP] = "「すぐに始める」のスコードは\nこの本体の中で再現されています。\nほかの参加方法は協力アドオンから。",
        [FR] = "L'escouade de Mission rapide est\nsimulée sur ce système. Les autres\nviennent de votre module coop.",
        [GE] = "Der Trupp von „Sofort ausrücken“ wird\nauf diesem System simuliert. Andere\nTrupps kommen über dein Koop-Add-on.",
        [IT] = "Il gruppo di \"Inizia subito\" è simulato\nsu questo sistema. Gli altri gruppi\narrivano dal tuo add-on cooperativo.",
        [SP] = "La patrulla de \"Jugar de inmediato\"\nse simula en este sistema. Las demás\nlas ofrece tu complemento cooperativo.",
        [KR] = "'바로 시작한다'의 스쿼드는\n이 기기 안에서 재현되고 있습니다.\n다른 참가 방법은 협동 애드온에서.",
        [CN] = "“立刻开始”的特遣队在本机上模拟运行，\n其他特遣队由联机插件提供。",
        [TW] = "「立刻開始」的特遣隊在本機上模擬運作，\n其他特遣隊由連線模組提供。",
    }, 1, ALL},
    // Tutorial: Squad Tasks, pages 1 and 3 (page 2, where to check them, stays)
    {TIPS, 321346841u, {
        [US] = "Squad tasks are small objectives your squad takes on together.\n"
               "A new set arrives when the last one's time is up. Squad mates\n"
               "chip in as they work, and your part earns you Material Tickets.",
        [JP] = "スコードミッションは、メンバー全員で挑む小さなミッションです。\n"
               "制限時間を過ぎると、新しいミッションが発生します。\n"
               "仲間も協力し、あなたの貢献に応じてマテリアルチケットを入手できます。",
        [FR] = "Les objectifs escouade sont de petits objectifs que l'escouade remplit\n"
               "ensemble. Une nouvelle série arrive quand le temps est écoulé. Vos\n"
               "camarades y contribuent, et votre part vous octroie des tickets de matériel.",
        [GE] = "Truppaufgaben sind kleine Ziele, die dein Trupp gemeinsam angeht.\n"
               "Ist die Zeit abgelaufen, werden neue zugeteilt. Deine Truppmitglieder\n"
               "helfen mit, und dein Anteil wird mit Materialtickets belohnt.",
        [IT] = "Le missioni di gruppo sono piccoli obiettivi che il gruppo affronta\n"
               "insieme. Allo scadere del tempo ne arriva una nuova serie. I compagni\n"
               "contribuiscono, e la tua parte ti garantisce dei buoni materiale.",
        [SP] = "Los encargos de patrulla son pequeños cometidos que la patrulla\n"
               "afronta unida. Al acabarse el tiempo, llega una nueva tanda. Tus\n"
               "compañeros colaboran y tu parte te aporta vales de material.",
        [KR] = "스쿼드 미션은 멤버 모두가 함께 도전하는 작은 미션입니다.\n"
               "시간이 다 되면 새로운 미션이 발생합니다.\n"
               "동료도 함께 협력하며, 자신의 기여에 따라 마테리얼 티켓을 획득할 수 있습니다.",
        [CN] = "特遣队要务是全体成员一起挑战的小型要务。\n"
               "时间结束后，就会出现新的要务。\n"
               "队员们也会出力，你的贡献可换得物料票券。",
        [TW] = "特遣隊要務是全體成員一起挑戰的小型要務。\n"
               "時間結束後，就會出現新的要務。\n"
               "隊員們也會出力，你的貢獻可換得物料票券。",
    }, 0, ALL},
    {TIPS, 2264848841u, {
        [US] = "A squad task icon marks your current tasks' targets.\n"
               "Everyone in the squad counts toward them,\n"
               "so clearing all five is a team effort!",
        [JP] = "目的の対象物には、スコードミッションサインが表示されます。\n"
               "メンバー全員の成果で、5つすべての達成を目指しましょう！",
        [FR] = "Vos objectifs escouade en cours sont marqués par une icône. Chaque\n"
               "membre y contribue : les remplir tous les cinq est un travail d'équipe !",
        [GE] = "Ein Truppaufgaben-Symbol kennzeichnet die Ziele eurer aktuellen Aufgaben.\n"
               "Jedes Truppmitglied zählt mit: Alle fünf zu erfüllen, ist Teamarbeit!",
        [IT] = "Gli obiettivi attuali sono contrassegnati da un'icona. Ogni membro\n"
               "contribuisce: completarli tutti e cinque è un lavoro di squadra!",
        [SP] = "Los objetivos actuales se marcarán con un icono de patrulla.\n"
               "Todos los miembros suman: ¡completar los cinco es cosa de equipo!",
        [KR] = "목적 대상물에는 스쿼드 미션 사인이 표시됩니다.\n"
               "멤버 모두의 성과를 모아 다섯 가지 목적을 모두 달성해 봅시다!",
        [CN] = "目标物会显示特遣队要务符号。\n"
               "所有成员的成果都会计入，齐心协力达成全部5个目的吧！",
        [TW] = "目標物會顯示特遣隊要務符號。\n"
               "所有成員的成果都會計入，齊心協力達成全部5個目的吧！",
    }, 0, ALL},
    // Tutorial: Online Mode and Offline Mode, the membership line
    {TIPS, 2198958457u, {
        [US] = "Your squad is simulated on this system,\nso no internet connection is needed.",
        [JP] = "スコードはこの本体の中で再現されるため\nインターネット通信は必要ありません。",
        [FR] = "Votre escouade est simulée sur ce système :\naucune connexion à Internet n'est nécessaire.",
        [GE] = "Dein Trupp wird auf diesem System simuliert,\ndaher ist keine Internetverbindung nötig.",
        [IT] = "Il tuo gruppo è simulato su questo sistema,\nquindi non serve una connessione a Internet.",
        [SP] = "Tu patrulla se simula en este sistema, así\nque no es necesaria una conexión a internet.",
        [KR] = "스쿼드는 이 기기 안에서 재현되므로\n인터넷 통신은 필요하지 않습니다.",
        [CN] = "特遣队在本机上模拟运行，\n因此不需要联网。",
        [TW] = "特遣隊在本機上模擬運作，\n因此不需要連上網路。",
    }, 0, ALL},
    {TIPS, 2198958457u, {
        [US] = "Quick Assignment's squad is simulated on this\nsystem; other squads come from your co-op add-on.",
        [JP] = "「すぐに始める」のスコードは本体内で再現され、\nほかのスコードは協力アドオンから参加します。",
        [FR] = "L'escouade de Mission rapide est simulée sur\nce système ; les autres viennent du module coop.",
        [GE] = "Der Trupp von „Sofort ausrücken“ wird simuliert,\nandere Trupps kommen über dein Koop-Add-on.",
        [IT] = "Il gruppo di \"Inizia subito\" è simulato qui;\ngli altri arrivano dal tuo add-on cooperativo.",
        [SP] = "La patrulla de \"Jugar de inmediato\" se simula;\nlas demás las ofrece tu complemento cooperativo.",
        [KR] = "'바로 시작한다'의 스쿼드는 이 기기에서 재현되며,\n다른 스쿼드에는 협동 애드온으로 참가합니다.",
        [CN] = "“立刻开始”的特遣队在本机上模拟运行，\n其他特遣队由联机插件提供。",
        [TW] = "「立刻開始」的特遣隊在本機上模擬運作，\n其他特遣隊由連線模組提供。",
    }, 1, ALL},
    // Squad screen: Quick Assignment's description (the game's own name for the card stays)
    {SCREENS, 3024467750u, {
        [US] = "Join a squad of BLADEs from across Mira.\n"
               "Recommended for players who want\nto enjoy the game at their own pace.",
        [JP] = "ミラ各地のブレイド隊員のスコードに参加します\n自分のペースでゲームを楽しみたい方にもオススメです",
        [FR] = "Rejoignez une escouade d'agents\ndu BLADE de tout Mira. Recommandé\n"
               "aux joueurs qui veulent jouer à leur rythme.",
        [GE] = "Tritt einem Trupp aus BLADEs aus ganz Mira\nbei. Empfohlen für Spieler, die das Spiel\n"
               "in ihrem eigenen Tempo genießen wollen.",
        [IT] = "Unisciti a un gruppo di BLADE di\ntutto Mira. Opzione consigliata per chi\n"
               "vuole godersi il gioco con i propri tempi.",
        [SP] = "Únete a una patrulla de BLADE de todo\nMira. Recomendado para usuarios que quieran\n"
               "disfrutar del juego a su propio ritmo.",
        [KR] = "미라 각지의 블레이드 대원 스쿼드에 참가합니다\n자신의 페이스대로 게임을 즐기고 싶은 분께 추천합니다",
        [CN] = "加入由米拉各地异刃队员组成的特遣队。\n推荐给想按照自己的节奏享受游戏乐趣的玩家。",
        [TW] = "加入由米拉各地神劍隊員組成的特遣隊。\n推薦給想以個人步調享受遊戲的玩家。",
    }, 0, ALL},
    // Messages
    {SCREENS, 1549847829u, {
        [US] = "Online mode is required to join a squad.\n(You can join a squad at any time from\n"
               "Main Menu > Online > Connect to Server.)",
        [JP] = "スコードに参加するには\nオンラインに接続する必要があります\n(後からでもメインメニュー＞オンライン＞\nオンライン接続から参加できます)",
        [FR] = "Pour rejoindre une escouade, vous devez jouer\nen ligne. (Vous pouvez en rejoindre une à tout\n"
               "moment via Menu principal > En ligne >\nConnexion au serveur.)",
        [GE] = "Trupp-Beitritt nur im Online-Modus möglich.\n(Du kannst jederzeit beitreten unter\n"
               "Hauptmenü > Online > Server-Verbindung\nherstellen.)",
        [IT] = "Per unirti a un gruppo è necessaria la modalità\nonline. (Puoi unirti in qualsiasi momento da\n"
               "Menu principale > Online > Collegati\nal server.)",
        [SP] = "Para unirte a una patrulla, debes jugar en\nlínea (puedes unirte cuando quieras desde\n"
               "el menú principal: \"En línea\" >\n\"Conectarse al servidor\").",
        [KR] = "스쿼드에 참가하려면\n온라인에 접속해야 합니다\n(나중에도 메인 메뉴 > 온라인 >\n온라인 접속에서 참가할 수 있습니다)",
        [CN] = "若要加入特遣队，需要切换至在线模式。\n（之后也可以从主菜单＞在线＞连接网络加入。）",
        [TW] = "若要加入特遣隊，需要切換至線上模式。\n（之後也可以從主選單＞線上＞連線加入）",
    }, 0, ALL},
    {SCREENS, 545504484u, {
        [US] = "In online mode, your squad and its members\nare simulated on this system. Nothing is\n"
               "uploaded or shared.",
        [JP] = "オンラインモードではスコードとメンバーが\nこの本体の中で再現されます\nデータのアップロードや公開は行われません",
        [FR] = "Lors du jeu en ligne, votre escouade\net ses membres sont simulés sur\nce système. Rien n'est envoyé\n"
               "ni partagé.",
        [GE] = "Im Online-Modus werden dein Trupp und seine\nMitglieder auf diesem System simuliert. Es\n"
               "wird nichts hochgeladen oder geteilt.",
        [IT] = "In modalità online, il gruppo e i suoi membri\nsono simulati su questo sistema. Nessun dato\n"
               "viene caricato o condiviso.",
        [SP] = "En el modo en línea, tu patrulla y sus\nmiembros se simulan en este sistema.\n"
               "No se sube ni se comparte nada.",
        [KR] = "온라인 모드에서는 스쿼드와 멤버가\n이 기기 안에서 재현됩니다\n데이터는 업로드되거나 공개되지 않습니다",
        [CN] = "在线模式下，特遣队及其成员在本机上模拟运行。\n不会上传或公开任何数据。",
        [TW] = "在線上模式下，特遣隊及其成員在本機上模擬運作。\n不會上傳或公開任何資料。",
    }, 0, ALL},
    // The load's online prompt: its message (written over the Messages line on the same row, 1549847829, while the
    // prompt is on), then its choices
    // (the last is the game's Play in Offline Mode). The Co-op (0x140a) and Hybrid (0x140b) rows are ones the DE
    // leaves blank and no code shows.
    {SCREENS, 1549847829u, {
        [US] = "How would you like to play?\nSimulated Online gives you a squad on this system.\n"
               "Co-op plays with your friends.\n(You can change this later in F1 > Game > Online mode.)",
    }, 0, PROMPT_COOP},
    {SCREENS, 1549847829u, {
        [US] = "How would you like to play?\nSimulated Online gives you a squad on this system.\n"
               "Co-op needs a co-op add-on.\n(You can change this later in F1 > Game > Online mode.)",
    }, 0, PROMPT_NO_COOP},
    {SCREENS, 0x5CCC5C05u, {[US] = "Simulated Online (Solo)"}, 0, PROMPT},
    {SCREENS, 0x2B79E083u, {[US] = "Co-op (Play with Friends)"}, 0, PROMPT},
    {SCREENS, 0x58FEA5E0u, {[US] = "Hybrid (Simulated + Friends)"}, 0, PROMPT},   // only while the Online mode row is Hybrid
};
enum { NLINES = sizeof lines / sizeof *lines };

// The squad screen's messages, and the tutorials' "simulated, no internet needed" lines, say what simulated online does
// with a squad, so while a co-op add-on serves a way into a squad (Hybrid; docs/sim-online/coop.md) such a line keeps
// the game's own words, or gives way to its hybrid line where it has one: the options a row speaks for (1u << OPT_*),
// none of which may be another owner's for the usual line to be written; 0 for lines about none of the squad's cards.
static unsigned card_options(uint32_t table, uint32_t row) {
    const unsigned ways_in = 1u << OPT_QUICK | 1u << OPT_FRIENDS | 1u << OPT_CREATE | 1u << OPT_PASSCODE;
    if (table == TIPS)   // Intro to Squads' and the Online Mode page's "simulated on this system" lines
        return row == 1947596136u || row == 2198958457u ? ways_in : 0;
    if (table != SCREENS) return 0;
    switch (row) {
    case 1549847829u: return 1u << OPT_CONNECT;   // "join a squad from Connect to Server"
    case 545504484u:   // "your squad and its members are simulated": not while an add-on serves a way into a squad
        return ways_in;
    default: return 0;
    }
}

// A card's own line (its name or description), or a Squad Tasks tutorial page, says what simulated online does with
// that card or with squad tasks, so it is written only while that option is ours: the option, 0 for other lines.
static unsigned card_ours(uint32_t table, uint32_t row) {
    if (table == TIPS)   // Intro to Squads' tasks line; Squad Tasks, pages 1 and 3
        return row == 1062925838u || row == 321346841u || row == 2264848841u ? 1u << OPT_TASKS : 0;
    if (table != SCREENS) return 0;
    switch (row) {
    case 3024467750u: return 1u << OPT_QUICK;   // Quick Assignment's description
    default: return 0;
    }
}

// The line is for the run as it is now: the prompt's lines while its patch set is on (by whether a co-op add-on is
// present); the others while simulated online is on, the card a line describes is ours, and either no card it speaks
// for is served by an add-on (the usual line) or one is (its hybrid line).
static int for_world(int k) {
    switch (lines[k].kind) {
    case PROMPT: return sim_online_prompt_on();
    case PROMPT_COOP: return sim_online_prompt_on() && online_coop_available();
    case PROMPT_NO_COOP: return sim_online_prompt_on() && !online_coop_available();
    }
    if (!sim_online_active()) return 0;
    unsigned opts = card_options(lines[k].table, lines[k].row), mine = card_ours(lines[k].table, lines[k].row);
    int ext = 0;
    for (int o = 0; o < OPT_COUNT; o++) {
        if (mine & 1u << o && !sim_owns(o)) return 0;
        ext |= opts & 1u << o && online_owner(o) == OWN_EXT;
    }
    if (lines[k].hybrid && !sim_owns(OPT_QUICK)) return 0;   // it says Quick Assignment's squad is ours
    return lines[k].hybrid ? ext : !ext;
}

// The rows the made file has our lines for, as apply placed them: where the row's string cell is in the file (and so
// in the game's copy of it), the cell's value for the game's own string, and its table (its start and the name's
// place and value, for the check that the game's copy is still that file). Per line: its row (index + 1, 0 = not
// placed, as with no text in the file's language) and its string's offset in the table's string table, the value the
// cell takes for it.
typedef struct { uint32_t cell, game, table, name_at, name; } Row;
static Row rows[NLINES];
static int nrows;
static uint8_t line_row[NLINES];
static uint32_t line_str[NLINES];

// The value a row's cell should have now: the last of its placed lines for the run as it is, else the game's own string.
static uint32_t wanted(int r) {
    uint32_t v = rows[r].game;
    for (int k = 0; k < NLINES; k++)
        if (line_row[k] == r + 1 && for_world(k)) v = line_str[k];
    return v;
}

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

// Bytes of a cell of each column type (the BDAT types 1..13).
static int type_size(uint8_t t) {
    static const uint8_t size[14] = {0, 1, 2, 4, 1, 2, 4, 4, 4, 4, 1, 4, 1, 2};
    return t < 14 ? size[t] : -1;
}

// in: one BDAT file; returns a new one with our lines in (malloc'd, size in *outn), *done the rows set to one of
// ours as the run starts; NULL when the file isn't one this reads. texts[k] is line k's text in the file's language,
// NULL when it has none (pick()); every line with a text goes in, since any can show after a change in the run.
static uint8_t *apply(const uint8_t *in, size_t n, const char *const texts[NLINES], size_t *outn, int *done) {
    *done = 0;
    nrows = 0;
    memset(line_row, 0, sizeof line_row);
    if (n > UINT32_MAX) return NULL;   // cells and offsets are 32-bit
    if (n < 16 || memcmp(in, "BDAT", 4)) return NULL;
    uint32_t count = rd32(in + 8);
    if (16 + 4ull * count > n) return NULL;
    size_t extra = 0;
    for (int i = 0; i < NLINES; i++) extra += texts[i] ? strlen(texts[i]) + 1 + 4 : 0;
    uint8_t *out = malloc(n + extra + 4ull * count + 16);
    if (!out) return NULL;
    memcpy(out, in, 16 + 4ull * count);
    size_t o = 16 + 4ull * count;
    unsigned char placed[NLINES] = {0};   // each line goes in once, so a file that repeats a table can't outgrow extra
    for (uint32_t i = 0; i < count; i++) {
        uint32_t start = rd32(in + 16 + 4 * i), end = i + 1 < count ? rd32(in + 20 + 4 * i) : (uint32_t)n;
        if (start < 16 + 4ull * count || start > end || end > n) goto bad;   // tables after the header, in order
        const uint8_t *t = in + start;
        size_t len = end - start;
        wr32(out + 16 + 4 * i, (uint32_t)o);
        int mine = 0;
        uint32_t so = 0, sl = 0;
        if (len >= 48 && !memcmp(t, "BDAT", 4) && rd32(t + 4) == 0x3004) {
            so = rd32(t + 40), sl = rd32(t + 44);
            if ((size_t)so + sl <= len && so + 5 <= len) {
                uint32_t name = rd32(t + so + 1);
                for (int k = 0; k < NLINES; k++) mine |= texts[k] && lines[k].table == name;
            }
        }
        if (!mine) {
            memcpy(out + o, t, len);
            o += len;
            continue;
        }
        // the table up to the end of its string table, then our lines after it
        uint8_t *nt = out + o;
        memcpy(nt, t, (size_t)so + sl);
        uint32_t cc = rd32(t + 8), rc = rd32(t + 12), co = rd32(t + 24), ro = rd32(t + 32), rl = rd32(t + 36);
        uint32_t name = rd32(t + so + 1), coff = 0, off = 0;
        int scol = -1;
        for (uint32_t c = 0; c < cc && (size_t)co + 3ull * c + 3 <= len; c++) {
            uint8_t ty = t[co + 3 * c];
            if (scol < 0 && (ty == 7 || ty == 11)) scol = (int)c, coff = off;
            int sz = type_size(ty);
            if (sz < 0) goto bad;
            off += (uint32_t)sz;
        }
        int keyed = cc && (size_t)co + 3 <= len && t[co] == 9;   // the first column is the row's id
        uint32_t nsl = sl;
        int first = nrows;   // this table's rows start here
        for (int k = 0; scol >= 0 && keyed && coff + 4 <= rl && k < NLINES; k++) {   // the string cell inside a row
            if (placed[k] || !texts[k] || lines[k].table != name) continue;
            for (uint32_t r = 0; r < rc && (size_t)ro + (r + 1ull) * rl <= so; r++) {   // rows lie before the strings
                if (rd32(t + ro + (size_t)r * rl) != lines[k].row) continue;
                uint32_t cell = (uint32_t)(o + ro + (size_t)r * rl + coff);
                int at = first;
                while (at < nrows && rows[at].cell != cell) at++;
                if (at == nrows)
                    rows[nrows++] = (Row){cell, rd32(t + ro + (size_t)r * rl + coff), (uint32_t)o, (uint32_t)(o + so + 1), name};
                size_t tl = strlen(texts[k]) + 1;
                memcpy(nt + so + nsl, texts[k], tl);
                line_row[k] = (uint8_t)(at + 1), line_str[k] = nsl;
                nsl += (uint32_t)tl;
                placed[k] = 1;
                break;
            }
        }
        for (int r = first; r < nrows; r++) {   // each row's cell as this run starts
            uint32_t v = wanted(r);
            wr32(out + rows[r].cell, v);
            *done += v != rows[r].game;
        }
        wr32(nt + 44, nsl);
        size_t tlen = (size_t)so + nsl;
        while (tlen % 4) nt[tlen++] = 0;
        o += tlen;
    }
    wr32(out + 12, (uint32_t)o);
    *outn = o;
    return out;
bad:
    free(out);
    return NULL;
}

// The language folder of a text file key ("bdat/jp/common_ms.bdat" -> JP), -1 for any other key. Only the game's nine
// folders count: a file we have no texts for is never ours to rebuild.
static int text_lang(const char *key) {
    if (!key || strncmp(key, "bdat/", 5)) return -1;
    for (int l = 0; l < NLANGS; l++) {
        size_t n = strlen(folders[l]);
        if (!strncmp(key + 5, folders[l], n) && key[5 + n] == '/' && !strcmp(key + 6 + n, TEXT_FILE)) return l;
    }
    return -1;
}

// In every Online mode: the mode can change in the run, and the load's online prompt is ours in Off too.
int sim_text_language(const char *key) { return sim_online_available() ? text_lang(key) : -1; }

// key NULL: whether our text files are wanted at all this run.
int sim_text_wanted(const char *key) {
    return key ? sim_text_language(key) >= 0 : sim_online_available();
}

// What goes in language lang's file: every line's text for that language (NULL where it has none: the game's own line
// stays for it). Returns the lines with a text; *for_run the rows that take one of ours as the run starts (a row's
// last line for the run with a text wins), *missing the lines for the run with no text.
static int pick(int lang, const char *texts[NLINES], int *for_run, int *missing) {
    int have = 0;
    *for_run = *missing = 0;
    for (int k = 0; k < NLINES; k++) {
        int on = for_world(k);
        texts[k] = lines[k].text[lang];
        have += texts[k] != NULL;
        int last = on && texts[k];
        for (int j = k + 1; last && j < NLINES; j++)
            last = !(lines[j].table == lines[k].table && lines[j].row == lines[k].row && lines[j].text[lang] && for_world(j));
        *for_run += last;
        *missing += on && !texts[k];
    }
    return have;
}

// The rows left as the game has them because another owner serves a card they speak for, while simulated online is on:
// rows of simulated online's lines none of which is for this run (a row whose hybrid line is written instead of its
// usual one is not left).
static int rows_left(void) {
    int n = 0;
    for (int k = 0; sim_online_active() && k < NLINES; k++) {
        if (lines[k].kind != ALL) continue;
        int first = 1, on = 0;
        for (int j = 0; j < NLINES; j++)
            if (lines[j].kind == ALL && lines[j].table == lines[k].table && lines[j].row == lines[k].row)
                first &= j >= k, on |= for_world(j);
        n += first && !on;
    }
    return n;
}

// The game's copy of the file we served (its reads: sim_text_note_read), for sim_text_refresh. The game may read the
// header into a scratch buffer first, so a read that ends before the first table is no copy of ours; the copy's start
// is a read's address less its file offset, and it counts once the reads into it span every table (from the header's
// end to the file's end).
static char served[1300];   // the host path of the file we made
static size_t served_n, tables_at;   // its size; where its first table starts (the header's end)
static uint8_t *copy;   // the game's whole copy, once read (published with release; the poll reads it)
static uint8_t *reading;   // fs_host's thread only: the copy being read in, and the span read so far
static uint64_t read_lo, read_hi;
static int refresh_wanted, tried;

// Every row of the load's online prompt went into the file we served (a text mod's copy may lack one, and the prompt
// has no text in another language): else the box keeps the game's own rows.
int sim_text_prompt_ready(void) {
    if (!served[0]) return 0;
    for (int k = 0; k < NLINES; k++)
        if (lines[k].kind != ALL && !line_row[k]) return 0;
    return 1;
}
int sim_text_tried(void) { return __atomic_load_n(&tried, __ATOMIC_ACQUIRE); }
int sim_text_is_ours(const char *host) { return served[0] && host && !strcmp(host, served); }

// fs_host.c read_file, for a file sim_text_is_ours said is ours: a read of it into guest memory.
void sim_text_note_read(void *buf, int64_t off, uint64_t n) {
    if (off < 0 || !n || (uint64_t)off + n <= tables_at) return;   // the header alone: maybe a scratch buffer
    uint8_t *base = (uint8_t *)buf - off;
    if (reading != base) reading = base, read_lo = (uint64_t)off, read_hi = (uint64_t)off + n;
    if ((uint64_t)off < read_lo) read_lo = (uint64_t)off;
    if ((uint64_t)off + n > read_hi) read_hi = (uint64_t)off + n;
    if (read_lo <= tables_at && read_hi >= served_n) __atomic_store_n(&copy, base, __ATOMIC_RELEASE);
}

// Points each row's cell in the game's copy at the wording now wanted (on the controller-read thread, after the
// Online mode changed; each cell is one aligned 4-byte store). A row whose table no longer looks as we made it, or
// whose cell holds a value that is neither the game's nor one of ours, is left: its wording then follows at the next
// start.
static void refresh_now(void) {
    int set = 0, left = 0;
    for (int r = 0; r < nrows; r++) {
        uint8_t *cell = copy + rows[r].cell, *name = copy + rows[r].name_at, *table = copy + rows[r].table;
        int ok = plat_mem_readable((uint64_t)(uintptr_t)table, 4) && plat_mem_readable((uint64_t)(uintptr_t)name, 4) &&
                 plat_mem_readable((uint64_t)(uintptr_t)cell, 4) && !memcmp(table, "BDAT", 4) && rd32(name) == rows[r].name;
        uint32_t now = ok ? rd32(cell) : 0, want = wanted(r);
        int known = ok && now == rows[r].game;
        for (int k = 0; ok && !known && k < NLINES; k++) known = line_row[k] == r + 1 && now == line_str[k];
        if (!known) {
            left++;
            continue;
        }
        if (now != want) wr32(cell, want), set++;
    }
    rt_log("sim online: text: %d row(s) changed in the game's copy%s", set,
           left ? "; some rows left as they were (the copy isn't as made)" : "");
}

void sim_text_refresh(void) { __atomic_store_n(&refresh_wanted, 1, __ATOMIC_RELAXED); }

// Every controller read (sim_online_poll): a refresh asked for before the game had read the whole file waits for it.
void sim_text_poll(void) {
    if (!__atomic_load_n(&refresh_wanted, __ATOMIC_RELAXED) || !__atomic_load_n(&copy, __ATOMIC_ACQUIRE)) return;
    __atomic_store_n(&refresh_wanted, 0, __ATOMIC_RELAXED);
    refresh_now();
}

// romfs_mods.c, for each file key the game asks for: a text file in a language the load's online prompt has no text
// for means the game runs in that language, so the prompt keeps the game's two choices.
void sim_text_note_key(const char *key) {
    static int said;
    int lang = text_lang(key);
    // once our file is served, its language is the game's (one file per run): a later key of another says nothing
    if (lang < 0 || served[0] || __atomic_load_n(&said, __ATOMIC_RELAXED)) return;
    int has = 1;
    for (int k = 0; k < NLINES; k++) has &= lines[k].kind == ALL || lines[k].text[lang] != NULL;
    if (!has && !__atomic_exchange_n(&said, 1, __ATOMIC_RELAXED)) sim_online_prompt_off("the game's language isn't English");
}

// The RomFS mount the game's text file came from: sim_build.c reads the game's other files from the same one.
static char seen_mount[64];
const char *sim_text_mount(void) { return seen_mount[0] ? seen_mount : NULL; }

// The file with our lines in the language of key, made from base (a host path: a text mod's copy or merge) or,
// without one, the game's own copy from its archive, written to <profile>/sim-online/<language folder>/ and its path
// copied to out. 0 when it can't be made, or has none of our lines: the caller serves what it would have served anyway.
static int serve(const char *key, const char *mount, const char *base, char *out, size_t cap);
int sim_text_serve(const char *key, const char *mount, const char *base, char *out, size_t cap) {
    if (mount) snprintf(seen_mount, sizeof seen_mount, "%s", mount);
    int ok = serve(key, mount, base, out, cap);
    __atomic_store_n(&tried, 1, __ATOMIC_RELEASE);   // made or not: sim_online_poll can now tell
    return ok;
}
static int serve(const char *key, const char *mount, const char *base, char *out, size_t cap) {
    int lang = text_lang(key);
    if (lang < 0) return 0;
    if (served[0]) {   // the rows, the refresh and the prompt's check follow one file: the language the game runs in
        rt_log("sim online: text: %s asked for after %s; the game's text stays for it", key, served);
        return 0;
    }
    const RtConfig *cfg = rt_config();
    if (!cfg || !cfg->profile) return 0;
    const char *texts[NLINES];
    int want = 0, missing = 0, have = pick(lang, texts, &want, &missing), away = rows_left();
    if (!have) {
        rt_log("sim online: text: none of our lines for %s (%d without a text in it, %d rows another owner serves); "
               "the game's text stays", key, missing, away);
        return 0;
    }
    uint64_t t0 = plat_now_ms();
    char why[200] = "";
    size_t n = 0;
    uint8_t *data;
    if (base) {
        uint64_t got = 0;
        data = plat_file_read(base, &got);
        n = (size_t)got;
        if (!data) snprintf(why, sizeof why, "the mods' copy can't be read");
    } else {
        data = bdat_game_copy(mount, key, &n, why, sizeof why);
    }
    if (!data) {
        rt_log("sim online: text: %s; the game's text stays", why);
        return 0;
    }
    size_t outn = 0;
    int done = 0;
    uint8_t *patched = apply(data, n, texts, &outn, &done);
    free(data);
    if (!patched) {
        rt_log("sim online: text: %s isn't a text file this reads; the game's text stays", key);
        return 0;
    }
    size_t hdr = 16 + 4ull * rd32(patched + 8);   // apply checked the header and its table count
    char dir[1200], file[1300];
    int dw = snprintf(dir, sizeof dir, "%s/sim-online/%s", cfg->profile, folders[lang]);   // one file per language
    if (dw < 0 || (size_t)dw >= sizeof dir) {   // a profile path this long: serve what would have been served
        rt_log("sim online: text: the profile path is too long; the game's text stays");
        free(patched);
        return 0;
    }
    plat_file_mkdir_p(dir);
    int w = snprintf(file, sizeof file, "%s/" TEXT_FILE, dir);
    int ok = w > 0 && (size_t)w < sizeof file && (size_t)w < cap && plat_file_write_atomic(file, patched, outn);
    free(patched);
    if (!ok) {
        rt_log("sim online: text: %s can't be written; the game's text stays", file);
        return 0;
    }
    strcpy(out, file);
    snprintf(served, sizeof served, "%s", file), served_n = outn, tables_at = hdr;
    // "lines" though both counts are rows: test scripts read this line's shape
    rt_log("sim online: text: %d of %d lines ours in %s (from %s, %llu ms); %d left as the game has them (%d without a "
           "text in this language, %d rows another owner serves)", done, want, key,
           base ? "the mods' copy" : "the game's copy", (unsigned long long)(plat_now_ms() - t0), missing + away,
           missing, away);
    return 1;
}
