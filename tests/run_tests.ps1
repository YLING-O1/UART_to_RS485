param(
    [string]$Compiler = 'gcc',
    [string]$OutputDirectory = (Join-Path $env:TEMP 'UART_to_RS485-tests')
)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path $PSScriptRoot -Parent
$compilerPath = (Get-Command $Compiler -ErrorAction Stop).Source
$compilerBin = (Split-Path $compilerPath -Parent) + '/'
New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
$testOutput = (Resolve-Path -LiteralPath $OutputDirectory).Path

function Build-Test([string]$Name, [string[]]$Sources, [string[]]$Defines = @(), [string]$Mock = 'modbus') {
    $compilerArgs = @('-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', "-B$compilerBin",
                      '-I', "tests/$Mock", '-I', 'HLY/Inc', '-I', 'inc')
    foreach ($definition in $Defines) { $compilerArgs += "-D$definition" }
    $compilerArgs += $Sources
    $compilerArgs += @('-o', (Join-Path $testOutput "$Name.exe"))
    & $compilerPath @compilerArgs
    if ($LASTEXITCODE -ne 0) { throw "编译失败：$Name" }
}

function Run-Test([string]$Name, [string[]]$Arguments = @()) {
    & (Join-Path $testOutput "$Name.exe") @Arguments
    if ($LASTEXITCODE -ne 0) { throw "测试失败：$Name $Arguments" }
}

Push-Location $projectRoot
try {
    Build-Test 'test_rtu' @('HLY/Src/modbus_rtu.c', 'tests/modbus/test_rtu.c')
    Run-Test 'test_rtu'
    Build-Test 'test_systick' @('src/systick.c', 'tests/modbus/test_systick.c') @('TEST_SYSTICK')
    Run-Test 'test_systick'
    Build-Test 'test_health' @('HLY/Src/app_health.c', 'tests/modbus/test_health.c') @('TEST_HEALTH')
    Run-Test 'test_health'
    Build-Test 'test_watchdog' @('HLY/Src/drv_watchdog.c', 'tests/modbus/test_watchdog.c') @('TEST_WATCHDOG')
    Run-Test 'test_watchdog'
    Build-Test 'test_startup' @('tests/modbus/test_startup.c') @('TEST_STARTUP')
    Run-Test 'test_startup'
    Build-Test 'test_uart' @('HLY/Src/drv_uart.c', 'HLY/Src/drv_rs485.c', 'tests/uart/test_uart.c') @() 'uart'
    Run-Test 'test_uart'

    $gatewaySources = @('HLY/Src/modbus_rtu.c', 'HLY/Src/app_modbus.c', 'tests/modbus/test_gateway.c')
    Build-Test 'test_gateway' $gatewaySources
    foreach ($scenario in 0..21) { Run-Test 'test_gateway' @("$scenario") }

    # 四组异速率/异格式组合，分别覆盖较快和较慢的上下游。
    $variants = @(
        @{ Name='fast_ttl'; Ttl=115200; Rs=9600; Tf='DRV_UART_8N2'; Rf='DRV_UART_8E1' },
        @{ Name='slow_ttl'; Ttl=9600; Rs=115200; Tf='DRV_UART_8O1'; Rf='DRV_UART_8N2' },
        @{ Name='mixed_parity'; Ttl=19200; Rs=38400; Tf='DRV_UART_8E1'; Rf='DRV_UART_8O1' },
        @{ Name='compat_8n1'; Ttl=57600; Rs=19200; Tf='DRV_UART_8N1'; Rf='DRV_UART_8N2' }
    )
    foreach ($variant in $variants) {
        $name = 'test_gateway_' + $variant.Name
        Build-Test $name $gatewaySources @(
            "APP_MODBUS_TTL_BAUDRATE=$($variant.Ttl)U", "APP_MODBUS_RS485_BAUDRATE=$($variant.Rs)U",
            "APP_MODBUS_TTL_FORMAT=$($variant.Tf)", "APP_MODBUS_RS485_FORMAT=$($variant.Rf)"
        )
        Write-Output "参数组合：$name"
        foreach ($scenario in @(18, 20, 21)) { Run-Test $name @("$scenario") }
    }
    Write-Output '全部主机测试通过：6 组核心/驱动测试，22 个默认网关场景，12 个异参数网关场景。'
} finally {
    Pop-Location
}
