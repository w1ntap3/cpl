#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARG_FLOAT_ELEMENTS 2
#define ARG_FLOAT_CELL_SIZE 0
#define ARG_FLOAT_ALPHA 1

#define BAYESIAN_OCCUPIED(p)                                                    \
  (0.8f * (p)) / (0.8f * (p) + 0.2f * (1.0f - (p)))

#define BAYESIAN_FREE(p)                                                        \
  (0.2f * (p)) / (0.2f * (p) + 0.8f * (1.0f - (p)))

#define PRIOR_PROB 0.5f
#define PROB_TOLERANCE 1e-6
#define INITIAL_MAP_SIZE 2

typedef struct {
  float **cells;
  int width;
  int height;
} OccupancyGrid;

typedef struct {
  int x;
  int y;
} Robot;

int raycast(double angle_deg, double distance_m, double cell_size_m,
            int ***out_cells, int *out_count);

static OccupancyGrid *create_grid(const int width, const int height);
static OccupancyGrid *create_initial_grid(void);
static void free_grid(OccupancyGrid *grid);
static int resize_grid(OccupancyGrid *grid, const int min_width,
                       const int min_height);
static inline float get_cell(const OccupancyGrid *grid, const int x,
                             const int y);
static inline void set_cell(OccupancyGrid *grid, const int x, const int y,
                            const float prob);
static inline uint8_t calculate_next_prob(const float prob, float *next_prob,
                                          const uint8_t measurement);
static int move_robot(OccupancyGrid *grid, Robot *robot, const char *command);
static int process_measurement(OccupancyGrid *grid, const Robot *robot,
                               const float cell_size, const float alpha,
                               const float sensor_angle,
                               const float sensor_distance);
static int write_grid(const OccupancyGrid *grid, const Robot *robot);

int main(int argc, char *argv[]) {
  if (argc != ARG_FLOAT_ELEMENTS + 1) {
    fprintf(stderr, "ERROR: invalid arguments\n");
    return 103;
  }

  float arg_floats[ARG_FLOAT_ELEMENTS];
  for (int i = 0; i < ARG_FLOAT_ELEMENTS; i++) {
    char *endptr;
    arg_floats[i] = strtof(argv[i + 1], &endptr);
    if (endptr == argv[i + 1] || *endptr != '\0' ||
        arg_floats[i] == HUGE_VALF) {
      fprintf(stderr, "ERROR: invalid arguments\n");
      return 103;
    }
  }

  if (arg_floats[ARG_FLOAT_CELL_SIZE] <= 0.0f ||
      arg_floats[ARG_FLOAT_ALPHA] < 0.0f ||
      arg_floats[ARG_FLOAT_ALPHA] > 360.0f) {
    fprintf(stderr, "ERROR: invalid arguments\n");
    return 103;
  }

  OccupancyGrid *grid = create_initial_grid();
  if (grid == NULL) {
    fprintf(stderr, "ERROR: unknown\n");
    return 100;
  }

  Robot robot = {.x = 1, .y = 1};

  while (1) {
    char token[64];
    int ret = scanf("%63s", token);
    if (ret == EOF) {
      break;
    }
    if (ret != 1) {
      fprintf(stderr, "ERROR: invalid sensor data\n");
      free_grid(grid);
      return 102;
    }

    if (!strcmp(token, "right") || !strcmp(token, "left") ||
        !strcmp(token, "up") || !strcmp(token, "down")) {
      if (!move_robot(grid, &robot, token)) {
        fprintf(stderr, "ERROR: unknown\n");
        free_grid(grid);
        return 100;
      }
      continue;
    }

    char *endptr;
    float sensor_angle = strtof(token, &endptr);
    if (endptr == token || *endptr != '\0') {
      fprintf(stderr, "ERROR: invalid sensor data\n");
      free_grid(grid);
      return 102;
    }

    ret = scanf("%63s", token);
    if (ret != 1) {
      fprintf(stderr, "ERROR: invalid sensor data\n");
      free_grid(grid);
      return 102;
    }

    float sensor_distance = strtof(token, &endptr);
    if (endptr == token || *endptr != '\0') {
      fprintf(stderr, "ERROR: invalid sensor data\n");
      free_grid(grid);
      return 102;
    }

    int measurement_ret =
        process_measurement(grid, &robot, arg_floats[ARG_FLOAT_CELL_SIZE],
                            arg_floats[ARG_FLOAT_ALPHA], sensor_angle,
                            sensor_distance);
    if (measurement_ret != 0) {
      free_grid(grid);
      return measurement_ret;
    }
  }

  if (ferror(stdin)) {
    fprintf(stderr, "ERROR: invalid sensor data\n");
    free_grid(grid);
    return 102;
  }

  if (!write_grid(grid, &robot)) {
    fprintf(stderr, "ERROR: unknown\n");
    free_grid(grid);
    return 100;
  }

  free_grid(grid);
  return 0;
}

static OccupancyGrid *create_grid(const int width, const int height) {
  OccupancyGrid *grid = malloc(sizeof(OccupancyGrid));
  if (grid == NULL) {
    return NULL;
  }

  grid->cells = malloc(height * sizeof(float *));
  if (grid->cells == NULL) {
    free(grid);
    return NULL;
  }

  for (int i = 0; i < height; i++) {
    grid->cells[i] = malloc(width * sizeof(float));
    if (grid->cells[i] == NULL) {
      for (int j = 0; j < i; j++) {
        free(grid->cells[j]);
      }
      free(grid->cells);
      free(grid);
      return NULL;
    }
    for (int j = 0; j < width; j++) {
      grid->cells[i][j] = PRIOR_PROB;
    }
  }

  grid->width = width;
  grid->height = height;
  return grid;
}

static OccupancyGrid *create_initial_grid(void) {
  OccupancyGrid *grid = create_grid(INITIAL_MAP_SIZE, INITIAL_MAP_SIZE);
  if (grid == NULL) {
    return NULL;
  }

  grid->cells[0][0] = 1.0f;
  grid->cells[0][1] = 0.0f;
  grid->cells[1][0] = 1.0f;
  grid->cells[1][1] = 1.0f;
  return grid;
}

static void free_grid(OccupancyGrid *grid) {
  if (grid == NULL) {
    return;
  }
  for (int i = 0; i < grid->height; i++) {
    free(grid->cells[i]);
  }
  free(grid->cells);
  free(grid);
}

static int resize_grid(OccupancyGrid *grid, const int min_width,
                       const int min_height) {
  int new_width = grid->width;
  int new_height = grid->height;
  if (min_width > new_width) {
    new_width = min_width;
  }
  if (min_height > new_height) {
    new_height = min_height;
  }
  if (new_width == grid->width && new_height == grid->height) {
    return 1;
  }

  float **new_cells = malloc(new_height * sizeof(float *));
  if (new_cells == NULL) {
    return 0;
  }

  for (int i = 0; i < new_height; i++) {
    new_cells[i] = malloc(new_width * sizeof(float));
    if (new_cells[i] == NULL) {
      for (int j = 0; j < i; j++) {
        free(new_cells[j]);
      }
      free(new_cells);
      return 0;
    }
    for (int j = 0; j < new_width; j++) {
      new_cells[i][j] = PRIOR_PROB;
    }
  }

  int row_offset = new_height - grid->height;
  for (int i = 0; i < grid->height; i++) {
    for (int j = 0; j < grid->width; j++) {
      new_cells[row_offset + i][j] = grid->cells[i][j];
    }
  }

  for (int i = 0; i < grid->height; i++) {
    free(grid->cells[i]);
  }
  free(grid->cells);

  grid->cells = new_cells;
  grid->width = new_width;
  grid->height = new_height;
  return 1;
}

static inline float get_cell(const OccupancyGrid *grid, const int x,
                             const int y) {
  return grid->cells[grid->height - 1 - y][x];
}

static inline void set_cell(OccupancyGrid *grid, const int x, const int y,
                            const float prob) {
  grid->cells[grid->height - 1 - y][x] = prob;
}

static inline uint8_t calculate_next_prob(const float prob, float *next_prob,
                                          const uint8_t measurement) {
  switch (measurement) {
  case 0:
    *next_prob = BAYESIAN_FREE(prob);
    break;
  case 1:
    *next_prob = BAYESIAN_OCCUPIED(prob);
    break;
  default:
    return 1;
  }
  return 0;
}

static int move_robot(OccupancyGrid *grid, Robot *robot, const char *command) {
  if (!strcmp(command, "right")) {
    robot->x++;
  } else if (!strcmp(command, "left")) {
    robot->x--;
  } else if (!strcmp(command, "up")) {
    robot->y++;
  } else {
    robot->y--;
  }

  if (!resize_grid(grid, robot->x + 1, robot->y + 1)) {
    return 0;
  }
  set_cell(grid, robot->x, robot->y, 0.0f);
  return 1;
}

static int process_measurement(OccupancyGrid *grid, const Robot *robot,
                               const float cell_size, const float alpha,
                               const float sensor_angle,
                               const float sensor_distance) {
  float map_angle = alpha + sensor_angle;
  int **cells = NULL;
  int count = 0;
  if (!raycast(map_angle, sensor_distance, cell_size, &cells, &count)) {
    fprintf(stderr, "ERROR: raycast failure\n");
    return 101;
  }

  int max_x = grid->width - 1;
  int max_y = grid->height - 1;
  for (int i = 0; i < count; i++) {
    int x = robot->x + cells[i][0];
    int y = robot->y + cells[i][1];
    if (x < 0 || y < 0) {
      continue;
    }
    if (x > max_x) {
      max_x = x;
    }
    if (y > max_y) {
      max_y = y;
    }
  }

  if (!resize_grid(grid, max_x + 1, max_y + 1)) {
    for (int i = 0; i < count; i++) {
      free(cells[i]);
    }
    free(cells);
    fprintf(stderr, "ERROR: unknown\n");
    return 100;
  }

  for (int i = 0; i < count; i++) {
    int x = robot->x + cells[i][0];
    int y = robot->y + cells[i][1];
    if (x < 0 || y < 0) {
      continue;
    }
    float next_prob;
    uint8_t measurement = (i == count - 1) ? 1 : 0;
    if (calculate_next_prob(get_cell(grid, x, y), &next_prob, measurement) !=
        0) {
      for (int j = 0; j < count; j++) {
        free(cells[j]);
      }
      free(cells);
      fprintf(stderr, "ERROR: unknown\n");
      return 100;
    }
    set_cell(grid, x, y, next_prob);
  }

  for (int i = 0; i < count; i++) {
    free(cells[i]);
  }
  free(cells);
  return 0;
}

static int write_grid(const OccupancyGrid *grid, const Robot *robot) {
  FILE *fp = fopen("out.txt", "w");
  if (fp == NULL) {
    return 0;
  }

  for (int i = 0; i < grid->height; i++) {
    for (int j = 0; j < grid->width; j++) {
      int y = grid->height - 1 - i;
      if (j == robot->x && y == robot->y) {
        fputc('*', fp);
      } else if (fabs(grid->cells[i][j] - PRIOR_PROB) < PROB_TOLERANCE) {
        fputc('-', fp);
      } else if (grid->cells[i][j] > PRIOR_PROB) {
        fputc('#', fp);
      } else {
        fputc(' ', fp);
      }
    }
    fputc('\n', fp);
  }

  fclose(fp);
  return 1;
}

int raycast(double angle_deg, double distance_m, double cell_size_m,
            int ***out_cells, int *out_count) {
  if (!out_cells || !out_count || distance_m < cell_size_m) {
    return 0;
  }

  double angle_rad = angle_deg * 3.14159265358979323846 / 180.0;
  double end_x = distance_m * cos(angle_rad);
  double end_y = distance_m * sin(angle_rad);
  int x0 = 0, y0 = 0;
  int x1 = (int)(end_x / cell_size_m);
  int y1 = (int)(end_y / cell_size_m);
  int dx = abs(x1 - x0);
  int dy = abs(y1 - y0);
  int sx = (x0 < x1) ? 1 : -1;
  int sy = (y0 < y1) ? 1 : -1;
  int err = dx - dy;

  int max_cells = dx + dy + 1;
  int **cells = malloc(max_cells * sizeof(int *));
  if (!cells) {
    return 0;
  }

  int count = 0;

  while (1) {
    cells[count] = malloc(2 * sizeof(int));
    if (!cells[count]) {
      for (int i = 0; i < count; i++) {
        free(cells[i]);
        cells[i] = NULL;
      }
      free(cells);
      cells = NULL;
      return 0;
    }
    cells[count][0] = x0;
    cells[count][1] = y0;
    count++;

    if (x0 == x1 && y0 == y1) {
      break;
    }

    int e2 = 2 * err;
    if (e2 > -dy) {
      err -= dy;
      x0 += sx;
    }
    if (e2 < dx) {
      err += dx;
      y0 += sy;
    }
  }

  *out_cells = cells;
  *out_count = count;
  return 1;
}
