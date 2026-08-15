//BIT SPENDER FOR PEBBLE v1.51
#include <pebble.h>

// --- PERSISTENT STORAGE KEYS ---
#define KEY_TIMESTAMP_V4 102
#define KEY_STATS_V4 103
#define KEY_TIMER_TARGET 104
#define KEY_TIMER_CATEGORY 105
#define KEY_STATS_V3 101 

// --- APP CONSTANTS ---
#define DAILY_BIT_GOAL 10
#define POMODORO_SECONDS (30 * 60)

// --- DATA STRUCTURES ---
typedef struct {
  int lifetime_bits;
  int active_days;
  int daily_history[4];   
  int monthly_history[3]; 
  int category_totals[3]; 
  int weekday_totals[7];  
  int time_blocks[4];     
  int today_bit_categories[DAILY_BIT_GOAL]; 
  int earliest_bit_logical_min; 
  int latest_bit_logical_min;   
  time_t today_first_bit_time;
  int quickest_full_spend_duration; 
  time_t quickest_full_spend_date;
} AppStats;

// --- STATE MACHINE ---
typedef enum {
  STATE_MAIN, 
  STATE_HELP,
  STATE_CAT_SELECT_TIMER, 
  STATE_CAT_SELECT_QUICK, 
  STATE_TIMER, 
  STATE_TIMER_CANCEL_CONFIRM,
  STATE_STATS,
  STATE_RESET_CONFIRM,
  STATE_RECOVERY // NEW: Secret data recovery menu
} AppState;

typedef enum {
  STATS_PAGE_OVERVIEW, STATS_PAGE_DAILY, STATS_PAGE_MONTHLY, STATS_PAGE_INSIGHTS
} StatsPage;

typedef enum {
  CAT_WORK, CAT_EXERCISE, CAT_CREATIVE, CAT_NONE
} Category;

// --- GLOBALS ---
static Window *s_main_window;
static Layer *s_canvas_layer;
static AppState s_current_state = STATE_MAIN;
static StatsPage s_current_stats_page = STATS_PAGE_OVERVIEW;

static AppStats s_stats;
static int s_timer_seconds = 0;
static Category s_current_category = CAT_NONE;
static char s_time_text[] = "30:00";

static AppTimer *s_anim_timer;
static int s_anim_progress = 0;
static bool s_is_animating = false;

static AppTimer *s_select_timer = NULL;
static bool s_select_long_triggered = false;
static bool s_ignore_first_select = true; 

static const GPathInfo RHOMBUS_PATH_INFO = {
  .num_points = 4,
  .points = (GPoint []) {{0, -14}, {14, 0}, {0, 14}, {-14, 0}}
};
static GPath *s_rhombus_path = NULL;

static const GPathInfo STAR_PATH_INFO = {
  .num_points = 10,
  .points = (GPoint []) {{0,-18}, {4,-6}, {16,-4}, {7,4}, {10,16}, {0,9}, {-10,16}, {-7,4}, {-16,-4}, {-4,-6}}
};
static GPath *s_star_path = NULL;

static const char* s_quotes[] = {
  "Ready to rock!", "Off to a great start!", "Gettin' it done!",
  "Pro at progress!", "Keep the momentum!", "Halfway there!",
  "Get it, champ!", "Almost done!", "Home stretch!",
  "Just one more!", "Absolute LEGEND, to bits!"
};

// --- HELPER LOGIC ---
static void clear_ignore_callback(void *data) {
  s_ignore_first_select = false;
}

static void format_logical_time(int logical_min, char* buffer) {
  if (logical_min == 9999 || logical_min == -1) { strcpy(buffer, "N/A"); return; }
  int real_h = (logical_min / 60 + 3) % 24;
  int real_m = logical_min % 60;
  int am_pm_h = real_h % 12;
  if (am_pm_h == 0) am_pm_h = 12;
  snprintf(buffer, 16, "%d:%02d %s", am_pm_h, real_m, real_h >= 12 ? "PM" : "AM");
}

static void check_and_reset_daily_bits() {
  time_t real_t = time(NULL);
  time_t shifted_t = real_t - (3 * 3600); 
  
  memset(&s_stats, 0, sizeof(AppStats));
  s_stats.earliest_bit_logical_min = 9999;
  s_stats.latest_bit_logical_min = -1;
  s_stats.quickest_full_spend_duration = 999999;

  if (persist_exists(KEY_STATS_V4)) {
    persist_read_data(KEY_STATS_V4, &s_stats, sizeof(AppStats));
  } else if (persist_exists(KEY_STATS_V3)) {
    // FIXED: The V3 struct was 92 bytes, not 60!
    persist_read_data(KEY_STATS_V3, &s_stats, 92); 
    persist_delete(KEY_STATS_V3);
  } else {
    s_stats.active_days = 1; 
  }

  if (persist_exists(KEY_TIMESTAMP_V4)) {
    time_t last_t = persist_read_int(KEY_TIMESTAMP_V4);
    int days_passed = (shifted_t / 86400) - (last_t / 86400);
    
    if (days_passed > 0) {
      s_stats.active_days++;
      memset(s_stats.today_bit_categories, 0, sizeof(s_stats.today_bit_categories));
      
      if (days_passed >= 4) {
        memset(s_stats.daily_history, 0, sizeof(s_stats.daily_history));
      } else {
        for (int i = 0; i < days_passed; i++) {
          s_stats.daily_history[0] = s_stats.daily_history[1];
          s_stats.daily_history[1] = s_stats.daily_history[2];
          s_stats.daily_history[2] = s_stats.daily_history[3];
          s_stats.daily_history[3] = 0;
        }
      }
      
      struct tm *now_tm = localtime(&shifted_t);
      struct tm *last_tm = localtime(&last_t);
      int months_passed = (now_tm->tm_year - last_tm->tm_year) * 12 + (now_tm->tm_mon - last_tm->tm_mon);
      
      if (months_passed > 0) {
        if (months_passed >= 3) memset(s_stats.monthly_history, 0, sizeof(s_stats.monthly_history));
        else {
          for (int i = 0; i < months_passed; i++) {
            s_stats.monthly_history[0] = s_stats.monthly_history[1];
            s_stats.monthly_history[1] = s_stats.monthly_history[2];
            s_stats.monthly_history[2] = 0;
          }
        }
      }
      persist_write_int(KEY_TIMESTAMP_V4, shifted_t);
      persist_write_data(KEY_STATS_V4, &s_stats, sizeof(AppStats));
    }
  } else {
    persist_write_int(KEY_TIMESTAMP_V4, shifted_t);
    persist_write_data(KEY_STATS_V4, &s_stats, sizeof(AppStats));
  }
}

static void anim_timer_callback(void *data) {
  s_anim_progress += 4; 
  if (s_anim_progress <= 100) {
    layer_mark_dirty(s_canvas_layer);
    s_anim_timer = app_timer_register(50, anim_timer_callback, NULL); 
  } else {
    s_is_animating = false; 
    layer_mark_dirty(s_canvas_layer);
  }
}

static void spend_bit() {
  if (s_stats.daily_history[3] < DAILY_BIT_GOAL) {
    time_t real_t = time(NULL);
    time_t shifted_t = real_t - (3 * 3600); 
    struct tm *real_now = localtime(&real_t);
    struct tm *shifted_now = localtime(&shifted_t);

    s_stats.today_bit_categories[s_stats.daily_history[3]] = s_current_category;
    s_stats.daily_history[3]++;
    s_stats.monthly_history[2]++;
    s_stats.lifetime_bits++;
    s_stats.category_totals[s_current_category]++;
    s_stats.weekday_totals[shifted_now->tm_wday]++; 

    int hour = real_now->tm_hour;
    if (hour >= 5 && hour < 12) s_stats.time_blocks[0]++; 
    else if (hour >= 12 && hour < 17) s_stats.time_blocks[1]++; 
    else if (hour >= 17 && hour < 22) s_stats.time_blocks[2]++; 
    else s_stats.time_blocks[3]++; 
    
    int log_hour = (hour < 3) ? (hour + 21) : (hour - 3);
    int log_min = log_hour * 60 + real_now->tm_min;
    
    if (log_min < s_stats.earliest_bit_logical_min) s_stats.earliest_bit_logical_min = log_min;
    if (log_min > s_stats.latest_bit_logical_min) s_stats.latest_bit_logical_min = log_min;
    
    if (s_stats.daily_history[3] == 1) {
      s_stats.today_first_bit_time = real_t;
    } else if (s_stats.daily_history[3] == DAILY_BIT_GOAL) {
      int duration = real_t - s_stats.today_first_bit_time;
      if (duration > 0 && duration < s_stats.quickest_full_spend_duration) {
        s_stats.quickest_full_spend_duration = duration;
        s_stats.quickest_full_spend_date = shifted_t; 
      }
    }
    
    persist_write_data(KEY_STATS_V4, &s_stats, sizeof(AppStats));
    persist_delete(KEY_TIMER_TARGET); 
    persist_delete(KEY_TIMER_CATEGORY);
    
    if (s_stats.daily_history[3] == DAILY_BIT_GOAL) {
      static const uint32_t firework_segments[] = { 200, 100, 200, 100, 400, 100, 600 };
      VibePattern pat = { .durations = firework_segments, .num_segments = ARRAY_LENGTH(firework_segments) };
      vibes_enqueue_custom_pattern(pat);
    } else {
      static const uint32_t coin_segments[] = { 50, 50, 150 };
      VibePattern coin_pat = { .durations = coin_segments, .num_segments = ARRAY_LENGTH(coin_segments) };
      vibes_enqueue_custom_pattern(coin_pat);
    }
    
    s_current_state = STATE_MAIN;
    s_is_animating = true;
    s_anim_progress = 0;
    anim_timer_callback(NULL);
  }
}

// --- DRAWING LOGIC ---
static void canvas_update_proc(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  int center_y = bounds.size.h / 2;
  int bits_spent_today = s_stats.daily_history[3];
  
  if (s_current_state == STATE_MAIN) {
    GColor bg_color = (bits_spent_today >= DAILY_BIT_GOAL) ? GColorIslamicGreen : GColorBlack;
    graphics_context_set_fill_color(ctx, bg_color);
    graphics_fill_rect(ctx, bounds, 0, GCornerNone);
    graphics_context_set_text_color(ctx, GColorWhite);
    
    graphics_draw_text(ctx, s_quotes[bits_spent_today], fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), 
                       GRect(10, 5, bounds.size.w - 20, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);

    char bits_text[16];
    snprintf(bits_text, sizeof(bits_text), "%d / 10", bits_spent_today);
    graphics_draw_text(ctx, bits_text, fonts_get_system_font(FONT_KEY_BITHAM_42_BOLD), 
                       GRect(0, center_y - (bounds.size.h * 28 / 100), bounds.size.w, 50), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
                       
    int spacing_x = bounds.size.w / 6; 
    int start_x = spacing_x; 
    int y_row1 = center_y + (bounds.size.h * 8 / 100);
    int y_row2 = center_y + (bounds.size.h * 26 / 100);
    
    for (int i = 0; i < DAILY_BIT_GOAL; i++) {
      int col = i % 5;
      int row = i / 5;
      GPoint center = GPoint(start_x + (col * spacing_x), (row == 0) ? y_row1 : y_row2);
      gpath_move_to(s_rhombus_path, center);
      
      if (i < bits_spent_today) {
        GColor bit_color = GColorWhite;
        if (s_stats.today_bit_categories[i] == CAT_WORK) bit_color = GColorRed;
        else if (s_stats.today_bit_categories[i] == CAT_EXERCISE) bit_color = GColorPictonBlue;
        else if (s_stats.today_bit_categories[i] == CAT_CREATIVE) bit_color = GColorChromeYellow;
        
        graphics_context_set_fill_color(ctx, bit_color);
        gpath_draw_filled(ctx, s_rhombus_path);
      } else {
        graphics_context_set_stroke_color(ctx, GColorDarkGray);
        graphics_context_set_stroke_width(ctx, 2);
        gpath_draw_outline(ctx, s_rhombus_path);
      }
    }

    if (s_is_animating) {
      if (bits_spent_today < DAILY_BIT_GOAL) {
        int x = (bounds.size.w * s_anim_progress) / 100;
        int y = bounds.size.h - ((bounds.size.h * s_anim_progress) / 100); 
        
        for (int p=0; p<12; p++) {
          int sx = (p * 47 + s_anim_progress * 8) % bounds.size.w;
          int sy = (p * 29 + s_anim_progress * 5) % bounds.size.h;
          graphics_context_set_fill_color(ctx, (p%2==0) ? GColorWhite : GColorYellow);
          graphics_fill_circle(ctx, GPoint(sx, sy), (p%3)+1);
        }

        graphics_context_set_stroke_color(ctx, GColorWhite);
        graphics_context_set_stroke_width(ctx, 3);
        graphics_draw_line(ctx, GPoint(x, y), GPoint(x - 35, y + 35)); 
        
        graphics_context_set_stroke_width(ctx, 2);
        graphics_draw_line(ctx, GPoint(x - 3, y - 3), GPoint(x - 28, y + 22)); 
        graphics_draw_line(ctx, GPoint(x + 3, y + 3), GPoint(x - 22, y + 28)); 

        gpath_move_to(s_star_path, GPoint(x, y));
        graphics_context_set_fill_color(ctx, GColorYellow);
        gpath_draw_filled(ctx, s_star_path);
        
      } else {
        int max_radius = bounds.size.h; 
        int current_radius = (max_radius * s_anim_progress) / 100;
        graphics_context_set_stroke_width(ctx, 4);
        graphics_context_set_stroke_color(ctx, GColorRed);
        graphics_draw_circle(ctx, GPoint(bounds.size.w/2, center_y), current_radius);
        if (s_anim_progress > 20) {
          int r2 = (max_radius * (s_anim_progress - 20)) / 100;
          graphics_context_set_stroke_color(ctx, GColorChromeYellow);
          graphics_draw_circle(ctx, GPoint(bounds.size.w/2, center_y), r2);
        }
      }
    }
  } 

  else if (s_current_state == STATE_HELP) {
    graphics_context_set_fill_color(ctx, GColorOxfordBlue);
    graphics_fill_rect(ctx, bounds, 0, GCornerNone);
    graphics_context_set_text_color(ctx, GColorWhite);
    
    graphics_draw_text(ctx, "ACTION LEGEND", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), 
                       GRect(0, 15, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
                       
    int y_start = 60;
    int spacing = 30;
    graphics_draw_text(ctx, "UP: Help", fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), GRect(10, y_start, bounds.size.w-20, 30), GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
    graphics_draw_text(ctx, "DN: Stats Menu", fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), GRect(10, y_start + spacing*1, bounds.size.w-20, 30), GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
    graphics_draw_text(ctx, "SEL: Start Timer", fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), GRect(10, y_start + spacing*2, bounds.size.w-20, 30), GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
    graphics_draw_text(ctx, "HOLD SEL: Quick Spend", fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), GRect(10, y_start + spacing*3, bounds.size.w-20, 30), GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
    graphics_draw_text(ctx, "SEL (in Timer): Cancel", fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), GRect(10, y_start + spacing*4, bounds.size.w-20, 30), GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
  }
  
  else if (s_current_state == STATE_CAT_SELECT_TIMER || s_current_state == STATE_CAT_SELECT_QUICK) {
    graphics_context_set_fill_color(ctx, GColorRed);
    graphics_fill_rect(ctx, GRect(0, 0, bounds.size.w, bounds.size.h/3), 0, GCornerNone);
    graphics_context_set_fill_color(ctx, GColorPictonBlue);
    graphics_fill_rect(ctx, GRect(0, bounds.size.h/3, bounds.size.w, bounds.size.h/3), 0, GCornerNone);
    graphics_context_set_fill_color(ctx, GColorChromeYellow);
    graphics_fill_rect(ctx, GRect(0, 2*(bounds.size.h/3), bounds.size.w, bounds.size.h/3), 0, GCornerNone);
    
    graphics_context_set_text_color(ctx, GColorWhite);
    graphics_draw_text(ctx, "UP: WORK", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), 
                       GRect(0, 15, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
    graphics_draw_text(ctx, "SEL: EXERCISE", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), 
                       GRect(0, bounds.size.h/3 + 15, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
    graphics_context_set_text_color(ctx, GColorBlack); 
    graphics_draw_text(ctx, "DN: CREATIVE", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), 
                       GRect(0, 2*(bounds.size.h/3) + 15, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
  }
  
  else if (s_current_state == STATE_TIMER) {
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_rect(ctx, bounds, 0, GCornerNone);
    
    GColor bg_color = (s_current_category == CAT_WORK) ? GColorRed : 
                      (s_current_category == CAT_EXERCISE) ? GColorPictonBlue : GColorChromeYellow;
                      
    int32_t current_angle = TRIG_MAX_ANGLE * s_timer_seconds / POMODORO_SECONDS;
    GRect circle_bounds = grect_inset(bounds, GEdgeInsets(10));
    
    graphics_context_set_fill_color(ctx, GColorDarkGray);
    graphics_fill_radial(ctx, circle_bounds, GOvalScaleModeFitCircle, 25, 0, TRIG_MAX_ANGLE);
    graphics_context_set_fill_color(ctx, bg_color);
    graphics_fill_radial(ctx, circle_bounds, GOvalScaleModeFitCircle, 25, 0, current_angle);
    
    graphics_context_set_text_color(ctx, GColorWhite);
    graphics_draw_text(ctx, s_time_text, fonts_get_system_font(FONT_KEY_BITHAM_30_BLACK), 
                       GRect(0, bounds.size.h/2 - 20, bounds.size.w, 40), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
  }

  else if (s_current_state == STATE_TIMER_CANCEL_CONFIRM) {
    graphics_context_set_fill_color(ctx, GColorRed);
    graphics_fill_rect(ctx, bounds, 0, GCornerNone);
    graphics_context_set_text_color(ctx, GColorWhite);
    
    graphics_draw_text(ctx, "CANCEL TIMER?", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), 
                       GRect(0, 10, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
                       
    graphics_draw_text(ctx, "UP: YES\n\nDN: NO", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), 
                       GRect(0, 80, bounds.size.w, 150), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
  }
  
  else if (s_current_state == STATE_RECOVERY) {
    // NEW SCREEN: Data Recovery
    graphics_context_set_fill_color(ctx, GColorDukeBlue);
    graphics_fill_rect(ctx, bounds, 0, GCornerNone);
    graphics_context_set_text_color(ctx, GColorWhite);
    
    graphics_draw_text(ctx, "DATA RECOVERY", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), 
                       GRect(0, 10, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
                       
    char rec_txt[64];
    snprintf(rec_txt, sizeof(rec_txt), "Bits: %d\nDays: %d", s_stats.lifetime_bits, s_stats.active_days);
    graphics_draw_text(ctx, rec_txt, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), 
                       GRect(0, 50, bounds.size.w, 60), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);

    graphics_draw_text(ctx, "UP: +10 Bits\nDN: +1 Day\nSEL: Save & Exit", fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), 
                       GRect(0, 120, bounds.size.w, 90), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
  }

  else if (s_current_state == STATE_STATS) {
    graphics_context_set_fill_color(ctx, GColorOxfordBlue);
    graphics_fill_rect(ctx, bounds, 0, GCornerNone);
    graphics_context_set_text_color(ctx, GColorWhite);
    
    time_t real_t = time(NULL);
    time_t shifted_t = real_t - (3 * 3600);
    char date_buffer[32];
    int max_graph_h = bounds.size.h - 90; 

    if (s_current_stats_page == STATS_PAGE_OVERVIEW) {
      char e_buf[16], l_buf[16], q_buf[32];
      format_logical_time(s_stats.earliest_bit_logical_min, e_buf);
      format_logical_time(s_stats.latest_bit_logical_min, l_buf);
      
      if (s_stats.quickest_full_spend_duration >= 999999) {
        strcpy(q_buf, "N/A");
      } else {
        struct tm *q_tm = localtime(&s_stats.quickest_full_spend_date);
        int hrs = s_stats.quickest_full_spend_duration / 3600;
        int mins = (s_stats.quickest_full_spend_duration % 3600) / 60;
        char day_str[16];
        strftime(day_str, sizeof(day_str), "%d/%m/%y", q_tm);
        snprintf(q_buf, sizeof(q_buf), "%dh %dm on %s", hrs, mins, day_str);
      }

      int max_bits_possible = s_stats.active_days * DAILY_BIT_GOAL;
      int avg_int = s_stats.active_days > 0 ? (s_stats.lifetime_bits / s_stats.active_days) : 0;
      int avg_dec = s_stats.active_days > 0 ? ((s_stats.lifetime_bits * 10) / s_stats.active_days) % 10 : 0;
      
      graphics_draw_text(ctx, "LIFETIME", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), 
                         GRect(0, 10, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
      
      int st_y = 45;
      int st_sp = 26; 
      
      char b1[32], b2[32], b3[32], b4[32], b5[32], b6[32];
      snprintf(b1, sizeof(b1), "Active Days: %d", s_stats.active_days);
      snprintf(b2, sizeof(b2), "Total Bits: %d / %d", s_stats.lifetime_bits, max_bits_possible);
      snprintf(b3, sizeof(b3), "Avg/Day: %d.%d", avg_int, avg_dec);
      snprintf(b4, sizeof(b4), "Earliest: %s", e_buf);
      snprintf(b5, sizeof(b5), "Latest: %s", l_buf);
      snprintf(b6, sizeof(b6), "Quickest: %s", q_buf);

      graphics_draw_text(ctx, b1, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), GRect(0, st_y, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
      graphics_draw_text(ctx, b2, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), GRect(0, st_y + st_sp*1, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
      graphics_draw_text(ctx, b3, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), GRect(0, st_y + st_sp*2, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
      graphics_draw_text(ctx, b4, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), GRect(0, st_y + st_sp*3, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
      graphics_draw_text(ctx, b5, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), GRect(0, st_y + st_sp*4, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
      graphics_draw_text(ctx, b6, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), GRect(0, st_y + st_sp*5, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
                         
    } else if (s_current_stats_page == STATS_PAGE_DAILY) {
      graphics_draw_text(ctx, "LAST 4 DAYS", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), 
                         GRect(0, 5, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
      
      int col_width = bounds.size.w / 4;
      int bar_width = 34; 
      
      for(int i = 0; i < 4; i++) {
        time_t past = shifted_t - ((3-i) * 86400);
        struct tm *past_tm = localtime(&past);
        
        int bits = s_stats.daily_history[i];
        int bar_h = (bits * max_graph_h) / DAILY_BIT_GOAL;
        
        int center_x = (i * col_width) + (col_width / 2);
        int bar_x = center_x - (bar_width / 2);
        
        graphics_context_set_fill_color(ctx, GColorPictonBlue);
        if (bits > 0 && bar_h < 2) bar_h = 2; 
        graphics_fill_rect(ctx, GRect(bar_x, bounds.size.h - 45 - bar_h, bar_width, bar_h), 0, GCornerNone);
        
        strftime(date_buffer, sizeof(date_buffer), "%d/%m", past_tm);
        char full_label[16];
        snprintf(full_label, sizeof(full_label), "%s\n%d/10", date_buffer, bits);
        
        graphics_draw_text(ctx, full_label, fonts_get_system_font(FONT_KEY_GOTHIC_14), 
                           GRect(bar_x - 5, bounds.size.h - 40, bar_width + 10, 40), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
      }
      
    } else if (s_current_stats_page == STATS_PAGE_MONTHLY) {
      graphics_draw_text(ctx, "LAST 3 MONTHS", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), 
                         GRect(0, 5, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
                         
      int col_width = bounds.size.w / 3;
      int bar_width = 46; 
      int month_max = 310; 
      
      for(int i = 0; i < 3; i++) {
        time_t past = shifted_t - ((2-i) * 2592000); 
        struct tm *past_tm = localtime(&past);
        
        int total_bits = s_stats.monthly_history[i]; 
        int bar_h = (total_bits * max_graph_h) / month_max; 
        
        int center_x = (i * col_width) + (col_width / 2);
        int bar_x = center_x - (bar_width / 2);
        
        graphics_context_set_fill_color(ctx, GColorChromeYellow);
        if (total_bits > 0 && bar_h < 2) bar_h = 2;
        graphics_fill_rect(ctx, GRect(bar_x, bounds.size.h - 45 - bar_h, bar_width, bar_h), 0, GCornerNone);
        
        strftime(date_buffer, sizeof(date_buffer), "%m/%y", past_tm);
        char full_label[16];
        snprintf(full_label, sizeof(full_label), "%s\n%d/%d", date_buffer, total_bits, month_max);
        
        graphics_draw_text(ctx, full_label, fonts_get_system_font(FONT_KEY_GOTHIC_14), 
                           GRect(bar_x - 10, bounds.size.h - 40, bar_width + 20, 40), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
      }
      
    } else if (s_current_stats_page == STATS_PAGE_INSIGHTS) {
      graphics_draw_text(ctx, "INSIGHTS", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), 
                         GRect(0, 5, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);

      if (s_stats.lifetime_bits == 0) {
        graphics_draw_text(ctx, "No data yet.\nSpend a bit to\nunlock insights!", 
                           fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), 
                           GRect(0, 80, bounds.size.w, 100), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
      } else {
        int max_wday_v = -1, max_wday_i = 0;
        for (int i=0; i<7; i++) if (s_stats.weekday_totals[i] > max_wday_v) { max_wday_v = s_stats.weekday_totals[i]; max_wday_i = i; }
        
        int max_time_v = -1, max_time_i = 0;
        for (int i=0; i<4; i++) if (s_stats.time_blocks[i] > max_time_v) { max_time_v = s_stats.time_blocks[i]; max_time_i = i; }
        
        int max_cat_v = -1, max_cat_i = 0;
        for (int i=0; i<3; i++) if (s_stats.category_totals[i] > max_cat_v) { max_cat_v = s_stats.category_totals[i]; max_cat_i = i; }

        const char *wdays[] = {"SUNDAY", "MONDAY", "TUESDAY", "WEDNESDAY", "THURSDAY", "FRIDAY", "SATURDAY"};
        const char *times[] = {"5 AM - 12 PM", "12 PM - 5 PM", "5 PM - 10 PM", "10 PM - 5 AM"};
        const char *cats[] = {"WORK", "EXERCISE", "CREATIVE"};

        char insight_txt[128];
        snprintf(insight_txt, sizeof(insight_txt), "Top Day:\n%s\n\nPeak Time:\n%s\n\nTop Focus:\n%s", 
                 wdays[max_wday_i], times[max_time_i], cats[max_cat_i]);
                         
        graphics_draw_text(ctx, insight_txt, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), 
                           GRect(0, 45, bounds.size.w, 180), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
      }
    }
  }
  
  else if (s_current_state == STATE_RESET_CONFIRM) {
    graphics_context_set_fill_color(ctx, GColorRed);
    graphics_fill_rect(ctx, bounds, 0, GCornerNone);
    graphics_context_set_text_color(ctx, GColorWhite);
    
    graphics_draw_text(ctx, "WARNING", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), 
                       GRect(0, 10, bounds.size.w, 30), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
                       
    graphics_draw_text(ctx, "Erase all data?\n\nUP: YES\n\nDN: NO", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), 
                       GRect(0, 60, bounds.size.w, 150), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
  }
}

// --- TICK TIMER LOGIC ---
static void tick_handler(struct tm *tick_time, TimeUnits units_changed) {
  if (s_current_state == STATE_TIMER) {
    time_t target = persist_read_int(KEY_TIMER_TARGET);
    time_t now = time(NULL);
    
    if (now >= target) {
      spend_bit();
    } else {
      s_timer_seconds = target - now;
      int mins = s_timer_seconds / 60;
      int secs = s_timer_seconds % 60;
      snprintf(s_time_text, sizeof(s_time_text), "%02d:%02d", mins, secs);
      layer_mark_dirty(s_canvas_layer);
    }
  }
}

// --- CUSTOM RAW CLICK LOGIC ---
static void select_single_click_logic() {
  if (s_is_animating || s_current_state == STATE_RESET_CONFIRM) return; 
  
  if (s_current_state == STATE_MAIN) {
    s_current_state = STATE_CAT_SELECT_TIMER;
  } else if (s_current_state == STATE_HELP) {
    s_current_state = STATE_MAIN;
  } else if (s_current_state == STATE_CAT_SELECT_TIMER || s_current_state == STATE_CAT_SELECT_QUICK) {
    s_current_category = CAT_EXERCISE;
    if (s_current_state == STATE_CAT_SELECT_QUICK) spend_bit();
    else { 
      persist_write_int(KEY_TIMER_TARGET, time(NULL) + POMODORO_SECONDS);
      persist_write_int(KEY_TIMER_CATEGORY, s_current_category);
      s_timer_seconds = POMODORO_SECONDS;
      snprintf(s_time_text, sizeof(s_time_text), "30:00");
      s_current_state = STATE_TIMER; 
    }
  } else if (s_current_state == STATE_TIMER) {
    s_current_state = STATE_TIMER_CANCEL_CONFIRM; 
  } else if (s_current_state == STATE_RECOVERY) {
    persist_write_data(KEY_STATS_V4, &s_stats, sizeof(AppStats));
    s_current_state = STATE_STATS; 
  } else if (s_current_state == STATE_STATS) {
    s_current_state = STATE_MAIN; 
  }
  layer_mark_dirty(s_canvas_layer);
}

static void select_long_timer_callback(void *data) {
  s_select_long_triggered = true;
  s_select_timer = NULL; 
  
  if (s_current_state == STATE_MAIN && !s_is_animating) {
    s_current_state = STATE_CAT_SELECT_QUICK; 
    layer_mark_dirty(s_canvas_layer);
  } else if (s_current_state == STATE_STATS && s_current_stats_page == STATS_PAGE_INSIGHTS) {
    s_current_state = STATE_RESET_CONFIRM; 
    layer_mark_dirty(s_canvas_layer);
  }
}

static void select_down_handler(ClickRecognizerRef recognizer, void *context) {
  if (s_ignore_first_select) return; 
  s_select_long_triggered = false;
  int delay = 0;
  if (s_current_state == STATE_MAIN) delay = 500; 
  else if (s_current_state == STATE_STATS && s_current_stats_page == STATS_PAGE_INSIGHTS) delay = 5000; 
  
  if (delay > 0) s_select_timer = app_timer_register(delay, select_long_timer_callback, NULL);
}

static void select_up_handler(ClickRecognizerRef recognizer, void *context) {
  if (s_ignore_first_select) return; 
  if (s_select_timer) {
    app_timer_cancel(s_select_timer);
    s_select_timer = NULL;
  }
  if (!s_select_long_triggered) select_single_click_logic();
}

// --- STANDARD UP/DOWN HANDLERS ---
static void up_click_handler(ClickRecognizerRef recognizer, void *context) {
  if (s_current_state == STATE_MAIN && !s_is_animating) {
    s_current_state = STATE_HELP; 
  } else if (s_current_state == STATE_HELP) {
    s_current_state = STATE_MAIN;
  } else if (s_current_state == STATE_CAT_SELECT_TIMER || s_current_state == STATE_CAT_SELECT_QUICK) {
    s_current_category = CAT_WORK;
    if (s_current_state == STATE_CAT_SELECT_QUICK) spend_bit();
    else { 
      persist_write_int(KEY_TIMER_TARGET, time(NULL) + POMODORO_SECONDS);
      persist_write_int(KEY_TIMER_CATEGORY, s_current_category);
      s_timer_seconds = POMODORO_SECONDS;
      snprintf(s_time_text, sizeof(s_time_text), "30:00");
      s_current_state = STATE_TIMER; 
    }
  } else if (s_current_state == STATE_STATS) {
    if (s_current_stats_page > 0) s_current_stats_page--;
  } else if (s_current_state == STATE_RECOVERY) {
    s_stats.lifetime_bits += 10;
  } else if (s_current_state == STATE_TIMER_CANCEL_CONFIRM) {
    persist_delete(KEY_TIMER_TARGET);
    persist_delete(KEY_TIMER_CATEGORY);
    s_current_state = STATE_MAIN;
  } else if (s_current_state == STATE_RESET_CONFIRM) {
    memset(&s_stats, 0, sizeof(AppStats));
    s_stats.earliest_bit_logical_min = 9999;
    s_stats.latest_bit_logical_min = -1;
    s_stats.quickest_full_spend_duration = 999999;
    s_stats.active_days = 1;
    
    time_t t = time(NULL) - (3 * 3600);
    persist_write_int(KEY_TIMESTAMP_V4, t);
    persist_write_data(KEY_STATS_V4, &s_stats, sizeof(AppStats));
    vibes_double_pulse(); 
    s_current_state = STATE_STATS; 
  }
  layer_mark_dirty(s_canvas_layer);
}

static void down_click_handler(ClickRecognizerRef recognizer, void *context) {
  if (s_current_state == STATE_MAIN && !s_is_animating) {
    s_current_state = STATE_STATS;
    s_current_stats_page = STATS_PAGE_OVERVIEW;
  } else if (s_current_state == STATE_HELP) {
    s_current_state = STATE_MAIN;
  } else if (s_current_state == STATE_CAT_SELECT_TIMER || s_current_state == STATE_CAT_SELECT_QUICK) {
    s_current_category = CAT_CREATIVE;
    if (s_current_state == STATE_CAT_SELECT_QUICK) spend_bit();
    else { 
      persist_write_int(KEY_TIMER_TARGET, time(NULL) + POMODORO_SECONDS);
      persist_write_int(KEY_TIMER_CATEGORY, s_current_category);
      s_timer_seconds = POMODORO_SECONDS;
      snprintf(s_time_text, sizeof(s_time_text), "30:00");
      s_current_state = STATE_TIMER; 
    }
  } else if (s_current_state == STATE_STATS) {
    if (s_current_stats_page < STATS_PAGE_INSIGHTS) s_current_stats_page++;
  } else if (s_current_state == STATE_RECOVERY) {
    s_stats.active_days += 1;
  } else if (s_current_state == STATE_TIMER_CANCEL_CONFIRM) {
    s_current_state = STATE_TIMER; 
  } else if (s_current_state == STATE_RESET_CONFIRM) {
    s_current_state = STATE_STATS; 
  }
  layer_mark_dirty(s_canvas_layer);
}

// SECRET LONG UP PRESS FOR RECOVERY
static void up_long_click_handler(ClickRecognizerRef recognizer, void *context) {
  if (s_current_state == STATE_STATS && s_current_stats_page == STATS_PAGE_OVERVIEW) {
    s_current_state = STATE_RECOVERY;
    layer_mark_dirty(s_canvas_layer);
  }
}

static void click_config_provider(void *context) {
  window_raw_click_subscribe(BUTTON_ID_SELECT, select_down_handler, select_up_handler, NULL);
  window_single_click_subscribe(BUTTON_ID_UP, up_click_handler);
  window_single_click_subscribe(BUTTON_ID_DOWN, down_click_handler);
  
  window_long_click_subscribe(BUTTON_ID_UP, 2000, up_long_click_handler, NULL);
}

// --- APP INIT ---
static void main_window_load(Window *window) {
  Layer *window_layer = window_get_root_layer(window);
  s_canvas_layer = layer_create(layer_get_bounds(window_layer));
  layer_set_update_proc(s_canvas_layer, canvas_update_proc);
  layer_add_child(window_layer, s_canvas_layer);
}

static void main_window_unload(Window *window) {
  layer_destroy(s_canvas_layer);
}

static void init() {
  check_and_reset_daily_bits(); 
  
  s_rhombus_path = gpath_create(&RHOMBUS_PATH_INFO);
  s_star_path = gpath_create(&STAR_PATH_INFO);

  if (persist_exists(KEY_TIMER_TARGET)) {
    time_t target = persist_read_int(KEY_TIMER_TARGET);
    s_current_category = persist_read_int(KEY_TIMER_CATEGORY);
    time_t now = time(NULL);
    if (now >= target) {
      spend_bit(); 
    } else {
      s_current_state = STATE_TIMER;    
      s_timer_seconds = target - now;
      int mins = s_timer_seconds / 60;
      int secs = s_timer_seconds % 60;
      snprintf(s_time_text, sizeof(s_time_text), "%02d:%02d", mins, secs);
    }
  }
  
  app_timer_register(750, clear_ignore_callback, NULL);

  s_main_window = window_create();
  window_set_click_config_provider(s_main_window, click_config_provider);
  window_set_window_handlers(s_main_window, (WindowHandlers) {
    .load = main_window_load,
    .unload = main_window_unload,
  });
  
  window_stack_push(s_main_window, true);
  tick_timer_service_subscribe(SECOND_UNIT, tick_handler);
}

static void deinit() {
  gpath_destroy(s_rhombus_path);
  gpath_destroy(s_star_path);
  window_destroy(s_main_window);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
