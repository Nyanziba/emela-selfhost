// The problems of `src/dense.emel` solved by Eigen, for the time that `emath` aims at. The numbers
// are the same, so the errors can be compared too.
//
//   c++ -O3 -DNDEBUG -I/opt/homebrew/include/eigen3 eigen.cpp -o eigen && time ./eigen cholesky 400

#include <Eigen/Dense>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using Matrix = Eigen::Matrix<double, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>;
using Vector = Eigen::VectorXd;

// `Common.Rng`.
static uint32_t step(uint32_t s) {
  s ^= s << 13;
  s ^= s >> 17;
  return s ^ (s << 5);
}

static uint32_t seed(int32_t n) {
  uint32_t mixed = uint32_t(n) * uint32_t(-1640531527) + 362437u;
  return step(step(mixed == 0 ? 88675123u : mixed));
}

static Matrix random(int rows, int columns, int32_t from) {
  Matrix m(rows, columns);
  uint32_t s = seed(from);
  for (int i = 0; i < rows * columns; i++) {
    s = step(s);
    m.data()[i] = -1.0 + 2.0 * (double(s >> 1) / 2147483648.0);
  }
  return m;
}

static Matrix positive(int n) {
  Matrix m = random(n, n, 1);
  Matrix a = m.transpose() * m;
  a.diagonal().array() += double(n);
  return a;
}

static Vector answer(int n) {
  return Vector::LinSpaced(n, 1.0, double(n));
}

static void report(const Vector &x) {
  double error = (x - answer(int(x.size()))).norm() / answer(int(x.size())).norm();
  printf("right: %s\nerror: %.17g\n", error < 1e-9 ? "True" : "False", error);
}

int main(int argc, char **argv) {
  if (argc != 3) {
    fprintf(stderr, "usage: eigen matmul|matvec|cholesky|ldlt|lu|qr|pivoted_qr|eigen|svd|mat3 SIZE\n");
    return 2;
  }
  const char *name = argv[1];
  int n = atoi(argv[2]);
  auto is = [&](const char *other) { return strcmp(name, other) == 0; };
  if (is("matmul")) {
    Matrix product = random(n, n, 1) * random(n, n, 2);
    printf("trace: %.17g\nnorm: %.17g\n", product.trace(), product.norm());
  } else if (is("matvec")) {
    Matrix m = random(n, n, 1);
    Vector x = answer(n);
    for (int i = 0; i < 100; i++) {
      Vector y = m * x;
      x = y * (1.0 / y.norm());
    }
    printf("norm: %.17g\n", (m * x).norm());
  } else if (is("cholesky")) {
    Matrix a = positive(n);
    report(a.llt().solve(a * answer(n)));
  } else if (is("ldlt")) {
    Matrix a = positive(n);
    report(a.ldlt().solve(a * answer(n)));
  } else if (is("lu")) {
    Matrix a = random(n, n, 1);
    report(a.partialPivLu().solve(a * answer(n)));
  } else if (is("qr")) {
    Matrix a = random(n * 2, n, 1);
    report(a.householderQr().solve(a * answer(n)));
  } else if (is("pivoted_qr")) {
    Matrix a = random(n * 2, n, 1);
    report(a.colPivHouseholderQr().solve(a * answer(n)));
  } else if (is("eigen")) {
    Matrix m = random(n, n, 1);
    Matrix a = m + m.transpose();
    Eigen::SelfAdjointEigenSolver<Matrix> e(a);
    Matrix back = e.eigenvectors() * e.eigenvalues().asDiagonal() * e.eigenvectors().transpose();
    double error = (back - a).norm() / a.norm();
    printf("right: %s\nerror: %.17g\nleast: %.17g\n", error < 1e-12 ? "True" : "False", error,
           e.eigenvalues()(0));
  } else if (is("svd")) {
    Matrix a = random(n * 2, n, 1);
    Eigen::JacobiSVD<Matrix, Eigen::ComputeThinU | Eigen::ComputeThinV> s(a);
    printf("rank: %d\n", int(s.rank()));
    report(s.solve(a * answer(n)));
  } else if (is("mat3")) {
    Eigen::Matrix3d turn, tilt, m = Eigen::Matrix3d::Identity();
    turn << 0.8, -0.6, 0.0, 0.6, 0.8, 0.0, 0.0, 0.0, 1.0;
    tilt << 1.0, 0.0, 0.0, 0.0, 0.28, -0.96, 0.0, 0.96, 0.28;
    Eigen::Vector3d v(1.0, 2.0, 3.0);
    for (int i = 0; i < n; i++) {
      m = ((m * turn) * tilt).transpose().eval();
      v = turn * v;
    }
    printf("determinant: %.17g\nvector: %.17g %.17g %.17g\n", m.determinant(), v.x(), v.y(), v.z());
  } else {
    fprintf(stderr, "there is no benchmark %s\n", name);
    return 2;
  }
}
