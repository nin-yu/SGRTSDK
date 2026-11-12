using System;
using System.Threading;
using System.Windows.Threading;
using SgrtSdk.Bps;

namespace SgrtSdk.Wpf
{
    /// <summary>
    /// 把原生线程上的回调安全转回 UI 线程。
    /// 不强制依赖 Dispatcher：非 WPF 宿主可直接用 <see cref="SynchronizationContext"/> 入口。
    /// </summary>
    public static class DispatcherExtensions
    {
        /// <summary>在 UI 线程执行；已在 UI 线程时同步执行，否则异步投递。</summary>
        public static void InvokeOnUiThread(this DispatcherObject target, Action action)
        {
            if (target is null) throw new ArgumentNullException(nameof(target));
            if (action is null) throw new ArgumentNullException(nameof(action));

            Dispatcher dispatcher = target.Dispatcher;
            if (dispatcher.CheckAccess())
            {
                action();
            }
            else
            {
                dispatcher.BeginInvoke(action);
            }
        }

        /// <summary>
        /// 投递到给定的同步上下文；context 为 null 或已在该上下文时直接执行。
        /// </summary>
        public static void PostToUiThread(this SynchronizationContext? context, Action action)
        {
            if (action is null) throw new ArgumentNullException(nameof(action));

            if (context is null || ReferenceEquals(context, SynchronizationContext.Current))
            {
                action();
            }
            else
            {
                context.Post(_ => action(), null);
            }
        }

        /// <summary>
        /// 订阅 BPS 点云/状态事件并转投到 UI 上下文。返回的对象用于取消订阅。
        /// </summary>
        /// <param name="context">
        /// UI 线程的 SynchronizationContext（WPF 里是 DispatcherSynchronizationContext.Current）；
        /// 传 null 表示回调线程直接执行。
        /// </param>
        public static IDisposable ForwardToUiThread(
            this BpsSession session,
            SynchronizationContext? context,
            Action<BpsCloudEventArgs> onCloud,
            Action<BpsStatusEventArgs>? onStatus = null)
        {
            if (session is null) throw new ArgumentNullException(nameof(session));
            if (onCloud is null) throw new ArgumentNullException(nameof(onCloud));

            EventHandler<BpsCloudEventArgs> cloudHandler =
                (_, e) => context.PostToUiThread(() => onCloud(e));
            EventHandler<BpsStatusEventArgs>? statusHandler = onStatus is null
                ? null
                : (_, e) => context.PostToUiThread(() => onStatus(e));

            session.CloudReceived += cloudHandler;
            if (statusHandler is not null)
            {
                session.StatusReceived += statusHandler;
            }

            return new Unsubscriber(() =>
            {
                session.CloudReceived -= cloudHandler;
                if (statusHandler is not null)
                {
                    session.StatusReceived -= statusHandler;
                }
            });
        }

        private sealed class Unsubscriber : IDisposable
        {
            private Action? _action;

            internal Unsubscriber(Action action) => _action = action;

            public void Dispose()
            {
                Interlocked.Exchange(ref _action, null)?.Invoke();
            }
        }
    }
}
